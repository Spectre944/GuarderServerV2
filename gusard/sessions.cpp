// Сессии: список. Выдача, присоединение, завершение — шаг 2 плана работ.
#include "handlers.h"

#include "auth.h"
#include "db.h"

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
