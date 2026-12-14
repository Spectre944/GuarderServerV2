// Пользователи: список, создание, изменение, справочник для Viewer.
#include "handlers.h"

#include "auth.h"
#include "crypto.h"
#include "db.h"

static const size_t MIN_PASSWORD = 8;

static void check_password(const std::string& pw, const char* field)
{
    if (pw.size() < MIN_PASSWORD)
        throw ApiError(API_BAD_REQUEST, "password must be at least 8 characters", field);
}

static void check_role_exists(nanodbc::connection& c, long long role)
{
    auto r = Query(c, "SELECT 1 FROM roles WHERE id = ?").i(role).run();
    if (!r.next())
        throw ApiError(API_BAD_REQUEST, "unknown role", "role");
}

// POST /api/user/list   { token }   — право users.manage
json h_user_list(Request& req)
{
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    Principal p = authenticate(c, req.body);
    require(p, "users.manage");

    auto r = nanodbc::execute(c,
        "SELECT id, login, name, role, phone, email, is_active, can_edit_threshold, "
        "  (password_hash IS NOT NULL) AS has_password, "
        "  (locked_until IS NOT NULL AND locked_until > UTC_TIMESTAMP()) AS locked, "
        "  " + sql_iso("created_at") + " AS created_at "
        "FROM users ORDER BY id");
    json items = json::array();
    while (r.next())
    {
        items.push_back({
            {"id", r.get<int>("id")},
            {"login", r.get<std::string>("login")},
            {"name", r.get<std::string>("name")},
            {"role", r.get<int>("role")},
            {"phone", js(col_str(r, "phone"))},
            {"email", js(col_str(r, "email"))},
            {"is_active", r.get<int>("is_active") != 0},
            {"can_edit_threshold", r.get<int>("can_edit_threshold") != 0},
            {"has_password", r.get<int>("has_password") != 0},
            {"locked", r.get<int>("locked") != 0},
            {"created_at", r.get<std::string>("created_at")},
        });
    }
    return {{"status", API_OK}, {"items", items}};
}

// POST /api/user/directory   { token, roles?: [1, 4] }   — право data.view_all
// Справочник для Viewer: без телефонов и email.
json h_user_directory(Request& req)
{
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    Principal p = authenticate(c, req.body);
    require(p, "data.view_all");

    std::string sql = "SELECT id, login, name, role, is_active FROM users";
    std::vector<long long> roles;
    if (req.body.contains("roles") && !req.body["roles"].is_null())
    {
        if (!req.body["roles"].is_array())
            throw ApiError(API_BAD_REQUEST, "roles must be an array", "roles");
        for (auto& v : req.body["roles"])
        {
            if (!v.is_number_integer())
                throw ApiError(API_BAD_REQUEST, "roles must contain integers", "roles");
            roles.push_back(v.get<long long>());
        }
    }
    if (!roles.empty())
    {
        sql += " WHERE role IN (";
        for (size_t i = 0; i < roles.size(); ++i)
            sql += i ? ",?" : "?";
        sql += ")";
    }
    sql += " ORDER BY name";
    Query q(c, sql);
    for (long long role : roles)
        q.i(role);
    auto r = q.run();
    json items = json::array();
    while (r.next())
    {
        items.push_back({
            {"id", r.get<int>("id")},
            {"login", r.get<std::string>("login")},
            {"name", r.get<std::string>("name")},
            {"role", r.get<int>("role")},
            {"is_active", r.get<int>("is_active") != 0},
        });
    }
    return {{"status", API_OK}, {"items", items}};
}

// POST /api/user/create   { token, login, password, name, role, phone?, email? }   — право users.manage
json h_user_create(Request& req)
{
    std::string login = req_str(req.body, "login", 50);
    std::string password = req_str(req.body, "password", 256);
    std::string name = req_str(req.body, "name", 100);
    long long role = req_int(req.body, "role");
    auto phone = opt_str(req.body, "phone", 20);
    auto email = opt_str(req.body, "email", 100);
    if (login.empty())
        throw ApiError(API_BAD_REQUEST, "login is empty", "login");
    if (name.empty())
        throw ApiError(API_BAD_REQUEST, "name is empty", "name");
    check_password(password, "password");

    auto lease = g_db.acquire();
    auto& c = lease.conn();
    Principal p = authenticate(c, req.body);
    require(p, "users.manage");
    check_role_exists(c, role);

    auto dup = Query(c, "SELECT 1 FROM users WHERE login = ?").s(login).run();
    if (dup.next())
        throw ApiError(API_BAD_REQUEST, "login already exists", "login");

    Query(c, "INSERT INTO users (login, name, role, phone, email, password_hash) VALUES (?, ?, ?, ?, ?, ?)")
        .s(login).s(name).i(role).s(phone).s(email).s(crypto::hash_password(password)).exec();
    auto r = nanodbc::execute(c, "SELECT LAST_INSERT_ID()");
    r.next();
    long long id = r.get<long long>(0);
    audit(c, p.user_id, "user.create", {{"user_id", id}, {"login", login}, {"role", role}});
    return {{"status", API_OK}, {"user_id", id}};
}

// POST /api/user/edit
//   админ:  { token, user_id, name?, phone?, email?, role?, is_active?, password?, can_edit_threshold? }
//   свой пароль (любая роль):  { token, old_password, password }
json h_user_edit(Request& req)
{
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    Principal p = authenticate(c, req.body);

    auto target = opt_int(req.body, "user_id");
    bool admin_mode = target.has_value();

    if (!admin_mode)
    {
        // Смена своего пароля: нужен старый пароль.
        std::string old_pw = req_str(req.body, "old_password", 256);
        std::string new_pw = req_str(req.body, "password", 256);
        check_password(new_pw, "password");
        auto r = Query(c, "SELECT password_hash FROM users WHERE id = ?").i(p.user_id).run();
        if (!r.next())
            throw ApiError(API_BAD_TOKEN, "invalid token");
        auto hash = col_str(r, "password_hash");
        if (!hash || !crypto::verify_password(old_pw, *hash))
            throw ApiError(API_BAD_LOGIN, "old password is wrong", "old_password");
        Query(c, "UPDATE users SET password_hash = ? WHERE id = ?")
            .s(crypto::hash_password(new_pw)).i(p.user_id).exec();
        revoke_user_tokens(c, p.user_id);
        audit(c, p.user_id, "user.password_change", json::object());
        return {{"status", API_OK}};
    }

    require(p, "users.manage");
    long long uid = *target;
    auto cur = Query(c, "SELECT role, is_active FROM users WHERE id = ?").i(uid).run();
    if (!cur.next())
        throw ApiError(API_NOT_FOUND, "user not found", "user_id");
    long long cur_role = cur.get<int>("role");
    bool cur_active = cur.get<int>("is_active") != 0;

    auto name = opt_str(req.body, "name", 100);
    auto phone = opt_str(req.body, "phone", 20);
    auto email = opt_str(req.body, "email", 100);
    auto role = opt_int(req.body, "role");
    auto active = opt_bool(req.body, "is_active");
    auto password = opt_str(req.body, "password", 256);
    auto can_edit = opt_bool(req.body, "can_edit_threshold");

    if (name && name->empty())
        throw ApiError(API_BAD_REQUEST, "name is empty", "name");
    if (role)
        check_role_exists(c, *role);
    if (password)
        check_password(*password, "password");
    if (uid == p.user_id && ((role && *role != cur_role) || (active && !*active)))
        throw ApiError(API_BAD_REQUEST, "admin cannot change own role or deactivate self", role ? "role" : "is_active");

    // Пустая строка в phone/email очищает поле.
    Query q(c,
        "UPDATE users SET "
        "  name = COALESCE(?, name), "
        "  phone = CASE WHEN ? IS NULL THEN phone WHEN ? = '' THEN NULL ELSE ? END, "
        "  email = CASE WHEN ? IS NULL THEN email WHEN ? = '' THEN NULL ELSE ? END, "
        "  role = COALESCE(?, role), "
        "  is_active = COALESCE(?, is_active), "
        "  can_edit_threshold = COALESCE(?, can_edit_threshold), "
        "  password_hash = COALESCE(?, password_hash), "
        "  failed_logins = CASE WHEN ? IS NULL THEN failed_logins ELSE 0 END, "
        "  locked_until = CASE WHEN ? IS NULL THEN locked_until ELSE NULL END "
        "WHERE id = ?");
    std::optional<std::string> hash;
    if (password)
        hash = crypto::hash_password(*password);
    q.s(name).s(phone).s(phone).s(phone).s(email).s(email).s(email).i(role);
    if (active) q.i(*active ? 1 : 0); else q.null();
    if (can_edit) q.i(*can_edit ? 1 : 0); else q.null();
    q.s(hash).s(hash).s(hash).i(uid);
    q.exec();

    bool role_changed = role && *role != cur_role;
    bool deactivated = active && !*active && cur_active;
    if (password || role_changed || deactivated)
        revoke_user_tokens(c, uid);

    json changed = json::array();
    for (const char* k : {"name", "phone", "email", "role", "is_active", "can_edit_threshold"})
        if (req.body.contains(k))
            changed.push_back(k);
    if (password)
        changed.push_back("password");
    audit(c, p.user_id, "user.edit", {{"user_id", uid}, {"fields", changed}});
    return {{"status", API_OK}};
}
