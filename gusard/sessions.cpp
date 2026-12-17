#include "handlers.h"
#include "auth.h"
#include "crypto.h"
#include "db.h"

json h_session_open(Request& req)
{
    auto serial = req_str(req.body, "serial", 50);
    auto uid = req_int(req.body, "user_id");
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    auto p = authenticate(c, req.body);
    require(p, "session.open");
    nanodbc::transaction tx(c);
    auto d = Query(c, "SELECT id,status FROM devices WHERE ser_num=? FOR UPDATE").s(serial).run();
    if (!d.next()) throw ApiError(API_DEVICE_NOT_FOUND, "device not found", "serial");
    if (d.get<int>("status")) throw ApiError(API_MAINTENANCE, "device is in maintenance", "serial");
    const auto did = d.get<int>("id");
    auto u = Query(c, "SELECT role FROM users WHERE id=? AND is_active=1 FOR UPDATE").i(uid).run();
    if (!u.next() || u.get<int>("role") != 1)
        throw ApiError(API_NOT_FOUND, "user not found", "user_id");

    // The device and operator locks serialize competing issues before the first snapshot.
    auto busy = Query(c, "SELECT s.id,u.name FROM sessions s JOIN users u ON u.id=s.user_id "
                         "WHERE s.live_device_key=?").i(did).run();
    if (busy.next())
        throw ApiError(API_DEVICE_BUSY, "device is busy", "",
            {{"session_id", busy.get<int>("id")}, {"user_name", busy.get<std::string>("name")}});
    auto other = Query(c, "SELECT s.id,d.ser_num FROM sessions s JOIN devices d ON d.id=s.device_id "
                          "WHERE s.live_user_key=?").i(uid).run();
    if (other.next())
        throw ApiError(API_USER_HAS_SESSION, "user has an active session", "",
            {{"session_id", other.get<int>("id")}, {"serial", other.get<std::string>("ser_num")}});
    const auto token = std::to_string(crypto::random_u63());
    Query(c, "INSERT INTO sessions(device_id,user_id,session_uid,start_time,opened_by) "
             "VALUES(?,?,?,UTC_TIMESTAMP(),?)").i(did).i(uid).s(token).i(p.user_id).exec();
    auto r = nanodbc::execute(c, "SELECT id," + sql_iso("start_time") +
                               " AS opened FROM sessions WHERE id=LAST_INSERT_ID()");
    if (!r.next()) throw std::runtime_error("missing inserted session");
    int sid = r.get<int>("id");
    auto opened = r.get<std::string>("opened");
    audit(c, p.user_id, "session.open", {{"user_id",uid}}, sid, did);
    tx.commit();
    return {{"status",0},{"session_id",sid},{"session_token",token},{"opened_at",opened}};
}

enum class SessionAction { End, Force, Cleared };

static json update_session(Request& req, SessionAction action)
{
    const auto sid = req_int(req.body, "session_id");
    const bool force = action == SessionAction::Force;
    const bool clear = action == SessionAction::Cleared;
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    auto p = authenticate(c, req.body);
    if (force) require(p, "session.force_close");
    else if (!has_permission(p.role, "session.end"))
        throw ApiError(API_END_FORBIDDEN, "cannot end session");
    auto reason = force ? req_str(req.body, "reason", 255) : std::string();
    if (force && reason.find_first_not_of(" \r\n\t") == std::string::npos)
        throw ApiError(API_BAD_REQUEST, "reason required", "reason");
    nanodbc::transaction tx(c);
    auto row = Query(c, "SELECT device_id,user_id,status,CAST(session_uid AS CHAR) AS secret,"
                        "flash_cleared_at IS NULL AS pending FROM sessions WHERE id=? FOR UPDATE").i(sid).run();
    if (!row.next()) throw ApiError(API_NOT_FOUND, "session not found", "session_id");
    int did = row.get<int>("device_id");
    bool active = row.get<std::string>("status") == "active";
    if (p.role != 0)
    {
        auto token = opt_str(req.body, "session_token", 20).value_or("");
        bool allowed = row.get<int>("user_id") == p.user_id && token == row.get<std::string>("secret");
        if (!allowed && clear && !active)
        {
            auto rescue = Query(c, "SELECT CAST(session_uid AS CHAR) AS secret FROM sessions "
                "WHERE live_device_key=? AND user_id=? AND id>? AND "
                "(SELECT MAX(id) FROM sessions WHERE device_id=? AND status<>'active')=? FOR UPDATE")
                .i(did).i(p.user_id).i(sid).i(did).i(sid).run();
            allowed = rescue.next() && token == rescue.get<std::string>("secret");
        }
        if (!allowed) throw ApiError(API_SESSION_FOREIGN, "session token mismatch");
    }
    if (clear && active) throw ApiError(API_BAD_REQUEST, "close session before confirming erase");
    if (clear && row.get<int>("pending"))
    {
        Query(c, "UPDATE sessions SET flash_cleared_at=UTC_TIMESTAMP() WHERE id=?").i(sid).exec();
        audit(c,p.user_id,"session.flash_cleared",json::object(),sid,did);
    }
    else if (active)
    {
        Query(c, "UPDATE sessions SET status=?,end_time=UTC_TIMESTAMP(),closed_by=?,closed_by_user=? WHERE id=?")
            .s(std::string(force ? "force_closed" : "closed")).s(std::string(p.role == 0 ? "admin" : "operator"))
            .i(p.user_id).i(sid).exec();
        audit(c,p.user_id,force ? "session.force_close" : "session.end",
              force ? json{{"reason",reason}} : json::object(),sid,did);
    }
    auto result = Query(c, "SELECT status," + sql_iso(clear ? "flash_cleared_at" : "end_time") +
                          " AS stamp FROM sessions WHERE id=?").i(sid).run();
    if (!result.next()) throw std::runtime_error("missing session");
    json response = {{"status",0}};
    if (!clear) response["session_status"] = result.get<std::string>("status");
    if (!force) response[clear ? "flash_cleared_at" : "closed_at"] = result.get<std::string>("stamp");
    tx.commit();
    return response;
}

json h_session_end(Request& r) { return update_session(r, SessionAction::End); }
json h_session_force_close(Request& r) { return update_session(r, SessionAction::Force); }
json h_session_flash_cleared(Request& r) { return update_session(r, SessionAction::Cleared); }

// POST /api/session/list   { token, status?: ["active"], limit?: 100, cursor?: <id> }
// Право data.view_all (админ, руководитель). Сортировка — новые сверху, курсор — id последней строки.
json h_session_list(Request& req)
{
    long long limit = opt_int(req.body, "limit").value_or(100);
    if (limit < 1 || limit > 500)
        throw ApiError(API_BAD_REQUEST, "limit must be 1..500", "limit");
    auto cursor = opt_int(req.body, "cursor");

    std::vector<std::string> statuses;
    if (req.body.contains("status") && !req.body["status"].is_null())
    {
        if (!req.body["status"].is_array())
            throw ApiError(API_BAD_REQUEST, "status must be an array", "status");
        for (auto& v : req.body["status"])
        {
            std::string s = v.is_string() ? v.get<std::string>() : "";
            if (s != "active" && s != "closed" && s != "force_closed")
                throw ApiError(API_BAD_REQUEST, "status must contain active, closed or force_closed", "status");
            statuses.push_back(s);
        }
    }

    auto lease = g_db.acquire();
    auto& c = lease.conn();
    Principal p = authenticate(c, req.body);
    require(p, "data.view_all");

    std::string sql =
        "SELECT s.id, s.status, s.user_id, u.name AS user_name, d.ser_num, "
        "  " + sql_iso("s.start_time") + " AS start_time, " + sql_iso("s.end_time") + " AS end_time, "
        "  " + sql_iso("s.flash_cleared_at") + " AS flash_cleared_at, s.closed_by, "
        "  (SELECT COUNT(*) FROM device_events e WHERE e.session_id = s.id) AS events, "
        "  (SELECT COUNT(*) FROM device_events e WHERE e.session_id = s.id AND e.event_type IN (3, 5, 9)) AS alarms, "
        "  (SELECT MAX(m.DER) FROM measurements m WHERE m.session_id = s.id) AS max_der "
        "FROM sessions s JOIN users u ON u.id = s.user_id JOIN devices d ON d.id = s.device_id "
        "WHERE 1 = 1";
    if (cursor)
        sql += " AND s.id < ?";
    if (!statuses.empty())
    {
        sql += " AND s.status IN (";
        for (size_t i = 0; i < statuses.size(); ++i)
            sql += i ? ",?" : "?";
        sql += ")";
    }
    sql += " ORDER BY s.id DESC LIMIT ?";

    Query q(c, sql);
    if (cursor)
        q.i(*cursor);
    for (auto& s : statuses)
        q.s(s);
    q.i(limit + 1);
    auto r = q.run();

    json items = json::array();
    long long last_id = 0;
    bool more = false;
    while (r.next())
    {
        if (static_cast<long long>(items.size()) == limit)
        {
            more = true;
            break;
        }
        last_id = r.get<long long>("id");
        items.push_back({
            {"session_id", last_id},
            {"status", r.get<std::string>("status")},
            {"user_id", r.get<int>("user_id")},
            {"user_name", r.get<std::string>("user_name")},
            {"serial", r.get<std::string>("ser_num")},
            {"start_time", r.get<std::string>("start_time")},
            {"end_time", js(col_str(r, "end_time"))},
            {"flash_cleared_at", js(col_str(r, "flash_cleared_at"))},
            {"closed_by", js(col_str(r, "closed_by"))},
            {"events", r.get<long long>("events")},
            {"alarms", r.get<long long>("alarms")},
            {"max_der", js(col_dbl(r, "max_der"))},
        });
    }
    return {{"status", API_OK}, {"items", items}, {"next_cursor", more ? json(last_id) : json(nullptr)}};
}
