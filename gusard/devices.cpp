// Приборы: список, регистрация, изменение.
#include "handlers.h"

#include "auth.h"
#include "db.h"

// Дата «ГГГГ-ММ-ДД» или пустая строка (очистить поле).
static std::optional<std::string> opt_date(const json& b, const char* key)
{
    auto v = opt_str(b, key, 10);
    if (v && !v->empty())
    {
        const std::string& s = *v;
        bool ok = s.size() == 10 && s[4] == '-' && s[7] == '-';
        for (size_t i = 0; ok && i < s.size(); ++i)
            if (i != 4 && i != 7 && (s[i] < '0' || s[i] > '9'))
                ok = false;
        if (!ok)
            throw ApiError(API_BAD_REQUEST, "date must be YYYY-MM-DD", key);
    }
    return v;
}

static void check_status(const std::optional<long long>& st)
{
    if (st && (*st < 0 || *st > 2))
        throw ApiError(API_BAD_REQUEST, "status must be 0, 1 or 2", "status");
}

// POST /api/device/status
json h_device_status(Request& req)
{
    const auto serial = req_str(req.body, "serial", 50);
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    require(authenticate(c, req.body), "devices.manage");

    auto row = Query(c,
        "SELECT d.id, d.ser_num, d.name, d.status, s.id AS sid, s.status AS state, "
        "s.user_id, u.name AS user_name, " + sql_iso("s.start_time") + " AS opened_at, "
        "(s.flash_cleared_at IS NULL) AS uncleared "
        "FROM devices d LEFT JOIN sessions s ON s.id = "
        "(SELECT MAX(t.id) FROM sessions t WHERE t.device_id = d.id) "
        "LEFT JOIN users u ON u.id = s.user_id WHERE d.ser_num = ?").s(serial).run();
    if (!row.next())
        throw ApiError(API_DEVICE_NOT_FOUND, "device not found", "serial");

    const int status = row.get<int>("status");
    const auto sid = col_int(row, "sid");
    const bool active = sid && row.get<std::string>("state") == "active";
    json session = nullptr;
    if (active)
        session = {{"session_id", *sid}, {"user_id", row.get<int>("user_id")},
                   {"user_name", row.get<std::string>("user_name")},
                   {"opened_at", row.get<std::string>("opened_at")}};
    return {{"status", API_OK},
            {"device", {{"id", row.get<int>("id")}, {"serial", row.get<std::string>("ser_num")},
                        {"name", js(col_str(row, "name"))}, {"status", status}, {"maintenance", status == 1}}},
            {"active_session", session}, {"last_session_id", js(sid)},
            {"flash_rescue_required", sid && !active && row.get<int>("uncleared") != 0}};
}

// POST /api/device/list   { token }   — право devices.manage или data.view_all
json h_device_list(Request& req)
{
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    Principal p = authenticate(c, req.body);
    if (!has_permission(p.role, "devices.manage") && !has_permission(p.role, "data.view_all"))
        throw ApiError(API_FORBIDDEN, "permission required: devices.manage or data.view_all");

    auto r = nanodbc::execute(c,
        "SELECT d.id, d.ser_num, d.name, d.device_type, d.status, d.battery, d.battery_capacity, "
        "  DATE_FORMAT(d.calibration_date, '%Y-%m-%d') AS calibration_date, "
        "  DATE_FORMAT(d.last_maintenance, '%Y-%m-%d') AS last_maintenance, "
        "  " + sql_iso("d.created_at") + " AS created_at, "
        "  s.id AS session_id, s.user_id, u.name AS user_name, " + sql_iso("s.start_time") + " AS opened_at "
        "FROM devices d "
        "LEFT JOIN sessions s ON s.device_id = d.id AND s.status = 'active' "
        "LEFT JOIN users u ON u.id = s.user_id "
        "ORDER BY d.ser_num");
    json items = json::array();
    while (r.next())
    {
        json active = nullptr;
        auto sid = col_int(r, "session_id");
        if (sid)
            active = {{"session_id", *sid}, {"user_id", r.get<int>("user_id")},
                      {"user_name", r.get<std::string>("user_name")}, {"opened_at", r.get<std::string>("opened_at")}};
        items.push_back({
            {"id", r.get<int>("id")},
            {"serial", r.get<std::string>("ser_num")},
            {"name", js(col_str(r, "name"))},
            {"device_type", r.get<int>("device_type")},
            {"status", r.get<int>("status")},
            {"battery", js(col_str(r, "battery"))},
            {"battery_capacity", js(col_int(r, "battery_capacity"))},
            {"calibration_date", js(col_str(r, "calibration_date"))},
            {"last_maintenance", js(col_str(r, "last_maintenance"))},
            {"created_at", r.get<std::string>("created_at")},
            {"active_session", active},
        });
    }
    return {{"status", API_OK}, {"items", items}};
}

// POST /api/device/add
//   { token, serial, name?, device_type?, battery?, battery_capacity?, calibration_date?, last_maintenance?, status? }
json h_device_add(Request& req)
{
    std::string serial = req_str(req.body, "serial", 50);
    if (serial.empty())
        throw ApiError(API_BAD_REQUEST, "serial is empty", "serial");
    auto name = opt_str(req.body, "name", 50);
    auto type = opt_int(req.body, "device_type");
    auto battery = opt_str(req.body, "battery", 50);
    auto capacity = opt_int(req.body, "battery_capacity");
    auto calib = opt_date(req.body, "calibration_date");
    auto maint = opt_date(req.body, "last_maintenance");
    auto status = opt_int(req.body, "status");
    check_status(status);

    auto lease = g_db.acquire();
    auto& c = lease.conn();
    Principal p = authenticate(c, req.body);
    require(p, "devices.manage");

    auto dup = Query(c, "SELECT 1 FROM devices WHERE ser_num = ?").s(serial).run();
    if (dup.next())
        throw ApiError(API_BAD_REQUEST, "serial already registered", "serial");

    Query(c, "INSERT INTO devices (ser_num, name, device_type, battery, battery_capacity, "
             "calibration_date, last_maintenance, status) "
             "VALUES (?, ?, COALESCE(?, 1), ?, ?, NULLIF(?, ''), NULLIF(?, ''), COALESCE(?, 0))")
        .s(serial).s(name).i(type).s(battery).i(capacity).s(calib).s(maint).i(status).exec();
    auto r = nanodbc::execute(c, "SELECT LAST_INSERT_ID()");
    r.next();
    long long id = r.get<long long>(0);
    audit(c, p.user_id, "device.add", {{"serial", serial}}, -1, id);
    return {{"status", API_OK}, {"device_id", id}};
}

// POST /api/device/edit
//   { token, serial, name?, device_type?, battery?, battery_capacity?, calibration_date?, last_maintenance?, status? }
// Пустая строка в name/battery/датах очищает поле. Перевод в обслуживание (1) или списание (2)
// принудительно закрывает активную сессию прибора.
json h_device_edit(Request& req)
{
    std::string serial = req_str(req.body, "serial", 50);
    auto name = opt_str(req.body, "name", 50);
    auto type = opt_int(req.body, "device_type");
    auto battery = opt_str(req.body, "battery", 50);
    auto capacity = opt_int(req.body, "battery_capacity");
    auto calib = opt_date(req.body, "calibration_date");
    auto maint = opt_date(req.body, "last_maintenance");
    auto status = opt_int(req.body, "status");
    check_status(status);

    auto lease = g_db.acquire();
    auto& c = lease.conn();
    Principal p = authenticate(c, req.body);
    require(p, "devices.manage");

    auto cur = Query(c, "SELECT id FROM devices WHERE ser_num = ?").s(serial).run();
    if (!cur.next())
        throw ApiError(API_DEVICE_NOT_FOUND, "device not found", "serial");
    long long id = cur.get<long long>("id");

    nanodbc::transaction tx(c);
    Query q(c,
        "UPDATE devices SET "
        "  name = CASE WHEN ? IS NULL THEN name ELSE NULLIF(?, '') END, "
        "  device_type = COALESCE(?, device_type), "
        "  battery = CASE WHEN ? IS NULL THEN battery ELSE NULLIF(?, '') END, "
        "  battery_capacity = COALESCE(?, battery_capacity), "
        "  calibration_date = CASE WHEN ? IS NULL THEN calibration_date ELSE NULLIF(?, '') END, "
        "  last_maintenance = CASE WHEN ? IS NULL THEN last_maintenance ELSE NULLIF(?, '') END, "
        "  status = COALESCE(?, status) "
        "WHERE id = ?");
    q.s(name).s(name).i(type).s(battery).s(battery).i(capacity).s(calib).s(calib).s(maint).s(maint).i(status).i(id);
    q.exec();

    long long closed = 0;
    if (status && *status != 0)
    {
        closed = Query(c,
            "UPDATE sessions SET status = 'force_closed', end_time = UTC_TIMESTAMP(), "
            "  closed_by = 'admin', closed_by_user = ? "
            "WHERE device_id = ? AND status = 'active'")
            .i(p.user_id).i(id).exec();
    }
    tx.commit();

    audit(c, p.user_id, "device.edit", {{"serial", serial}, {"force_closed_sessions", closed}}, -1, id);
    return {{"status", API_OK}, {"force_closed_sessions", closed}};
}
