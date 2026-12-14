#include "auth.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <shared_mutex>

#include "config.h"
#include "crypto.h"
#include "db.h"
#include "log.h"

// ---------------------------------------------------------------------------
// Права ролей (кэш таблиц roles и role_permissions)
// ---------------------------------------------------------------------------
namespace
{
std::shared_mutex g_perm_mutex;
std::map<int, std::set<std::string>> g_perms;
std::map<int, std::set<std::string>> g_clients;
std::chrono::steady_clock::time_point g_perm_loaded;

std::set<std::string> split_set(const std::string& s)
{
    std::set<std::string> out;
    size_t start = 0;
    while (start <= s.size())
    {
        size_t comma = s.find(',', start);
        std::string item = s.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (!item.empty())
            out.insert(item);
        if (comma == std::string::npos)
            break;
        start = comma + 1;
    }
    return out;
}

void maybe_reload(nanodbc::connection& c)
{
    {
        std::shared_lock<std::shared_mutex> lock(g_perm_mutex);
        if (std::chrono::steady_clock::now() - g_perm_loaded < std::chrono::seconds(60))
            return;
    }
    load_permissions(c);
}

bool is_token_format(const std::string& t)
{
    if (t.size() != 64)
        return false;
    return std::all_of(t.begin(), t.end(), [](char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

bool is_client(const std::string& c)
{
    return c == "android" || c == "admin" || c == "web";
}
}

void load_permissions(nanodbc::connection& c)
{
    std::map<int, std::set<std::string>> perms, clients;
    auto r = nanodbc::execute(c, "SELECT id, clients FROM roles");
    while (r.next())
        clients[r.get<int>(0)] = split_set(r.get<std::string>(1, std::string()));
    auto p = nanodbc::execute(c, "SELECT role_id, permission FROM role_permissions");
    while (p.next())
        perms[p.get<int>(0)].insert(p.get<std::string>(1));
    std::unique_lock<std::shared_mutex> lock(g_perm_mutex);
    g_perms.swap(perms);
    g_clients.swap(clients);
    g_perm_loaded = std::chrono::steady_clock::now();
}

bool has_permission(int role, const std::string& perm)
{
    std::shared_lock<std::shared_mutex> lock(g_perm_mutex);
    auto it = g_perms.find(role);
    return it != g_perms.end() && it->second.count(perm) > 0;
}

bool role_allows_client(int role, const std::string& client)
{
    std::shared_lock<std::shared_mutex> lock(g_perm_mutex);
    auto it = g_clients.find(role);
    return it != g_clients.end() && it->second.count(client) > 0;
}

void require(const Principal& p, const std::string& perm)
{
    if (!has_permission(p.role, perm))
        throw ApiError(API_FORBIDDEN, "permission required: " + perm);
}

// ---------------------------------------------------------------------------
// Токены
// ---------------------------------------------------------------------------
Principal authenticate(nanodbc::connection& c, const json& body)
{
    maybe_reload(c);
    std::string token;
    if (body.contains("token") && body["token"].is_string())
        token = body["token"].get<std::string>();
    if (!is_token_format(token))
        throw ApiError(API_BAD_TOKEN, "invalid token");

    Principal p;
    p.token_hash = crypto::blake2b256_hex(token);
    auto r = Query(c,
        "SELECT t.user_id, t.client, "
        "  TIMESTAMPDIFF(SECOND, t.last_used_at, UTC_TIMESTAMP()) AS idle, "
        "  TIMESTAMPDIFF(SECOND, UTC_TIMESTAMP(), t.expires_at) AS left_s, "
        "  u.login, u.name, u.role, u.is_active, u.can_edit_threshold, "
        "  t.revoked_at IS NOT NULL AS revoked, t.revoke_reason, " + sql_iso("t.revoked_at") + " AS revoked_iso "
        "FROM auth_tokens t JOIN users u ON u.id = t.user_id "
        "WHERE t.token_hash = UNHEX(?) AND t.expires_at > UTC_TIMESTAMP()")
        .s(p.token_hash).run();
    if (!r.next())
        throw ApiError(API_BAD_TOKEN, "invalid token");
    if (r.get<int>("revoked") != 0)
    {
        // Токен выбит входом с другого устройства: отдельный код, чтобы клиент не входил заново молча
        // и два телефона с одним QR не выбивали друг друга по кругу.
        if (col_str(r, "revoke_reason").value_or("") == "displaced")
            throw ApiError(API_DISPLACED, "signed in on another device", std::string(),
                           {{"displaced_at", r.get<std::string>("revoked_iso")}});
        throw ApiError(API_BAD_TOKEN, "invalid token");
    }

    p.user_id = r.get<int>("user_id");
    p.client = r.get<std::string>("client");
    long long idle = r.get<long long>("idle");
    p.expires_in = r.get<long long>("left_s");
    p.login = r.get<std::string>("login");
    p.name = r.get<std::string>("name");
    p.role = r.get<int>("role");
    bool active = r.get<int>("is_active") != 0;
    p.can_edit_threshold = r.get<int>("can_edit_threshold") != 0;
    if (!active || !role_allows_client(p.role, p.client))
        throw ApiError(API_BAD_TOKEN, "invalid token");

    // Скользящий срок: продлеваем не чаще раза в минуту, чтобы не писать в БД на каждый запрос.
    if (idle >= 60)
    {
        long long ttl = token_ttl_seconds(p.client);
        Query(c,
            "UPDATE auth_tokens SET last_used_at = UTC_TIMESTAMP(), "
            "  expires_at = LEAST(DATE_ADD(created_at, INTERVAL ? DAY), "
            "                     DATE_ADD(UTC_TIMESTAMP(), INTERVAL ? SECOND)) "
            "WHERE token_hash = UNHEX(?)")
            .i(g_cfg.token_max_days).i(ttl).s(p.token_hash).exec();
        auto e = Query(c, "SELECT TIMESTAMPDIFF(SECOND, UTC_TIMESTAMP(), expires_at) AS left_s "
                          "FROM auth_tokens WHERE token_hash = UNHEX(?)")
                     .s(p.token_hash).run();
        if (e.next())
            p.expires_in = e.get<long long>("left_s");
    }
    return p;
}

void revoke_user_tokens(nanodbc::connection& c, long long user_id)
{
    Query(c, "UPDATE auth_tokens SET revoked_at = UTC_TIMESTAMP(), revoke_reason = 'user_changed' "
             "WHERE user_id = ? AND revoked_at IS NULL")
        .i(user_id).exec();
}

void audit(nanodbc::connection& c, long long actor_id, const std::string& action, const json& details,
           long long session_id, long long device_id)
{
    try
    {
        Query q(c, "INSERT INTO audit_log (ts, actor_id, action, session_id, device_id, details) "
                   "VALUES (UTC_TIMESTAMP(), ?, ?, ?, ?, ?)");
        if (actor_id >= 0) q.i(actor_id); else q.null();
        q.s(action);
        if (session_id >= 0) q.i(session_id); else q.null();
        if (device_id >= 0) q.i(device_id); else q.null();
        q.s(details.dump());
        q.exec();
    }
    catch (const std::exception& e)
    {
        // Сбой аудита не должен ломать основное действие.
        applog::error("audit " + action + ": " + e.what());
    }
}

json settings_block(nanodbc::connection& c, const Principal& p)
{
    double threshold = 0.3;
    auto r = nanodbc::execute(c, "SELECT value FROM settings WHERE name = 'der_threshold'");
    if (r.next())
    {
        try
        {
            threshold = std::stod(r.get<std::string>(0));
        }
        catch (...)
        {
        }
    }
    return {
        {"threshold", threshold},
        {"can_edit_threshold", p.can_edit_threshold},
        {"can_start_session", has_permission(p.role, "session.start")},
        {"can_end_session", has_permission(p.role, "session.end")},
        {"allow_device_swap", has_permission(p.role, "session.swap_device")},
        {"allow_takeover", has_permission(p.role, "session.takeover")},
    };
}

static json user_block(const Principal& p)
{
    return {{"id", p.user_id}, {"login", p.login}, {"name", p.name}, {"role", p.role}};
}

// ---------------------------------------------------------------------------
// POST /api/user/login   { login, password, client }
// ---------------------------------------------------------------------------
static void register_failure(nanodbc::connection& c, long long user_id, long long failed, bool recent)
{
    long long count = recent ? failed + 1 : 1;
    if (count >= g_cfg.login_max_failures)
    {
        Query(c, "UPDATE users SET failed_logins = 0, last_failed_at = UTC_TIMESTAMP(), "
                 "locked_until = DATE_ADD(UTC_TIMESTAMP(), INTERVAL ? MINUTE) WHERE id = ?")
            .i(g_cfg.login_lock_min).i(user_id).exec();
        applog::warn("user " + std::to_string(user_id) + " locked after failed logins");
    }
    else
    {
        Query(c, "UPDATE users SET failed_logins = ?, last_failed_at = UTC_TIMESTAMP() WHERE id = ?")
            .i(count).i(user_id).exec();
    }
}

json h_user_login(Request& req)
{
    std::string login = req_str(req.body, "login", 50);
    std::string password = req_str(req.body, "password", 256);
    std::string client = req_str(req.body, "client", 16);
    if (!is_client(client))
        throw ApiError(API_BAD_REQUEST, "client must be android, admin or web", "client");
    auto device_uid = opt_str(req.body, "device_uid", 64);
    if (device_uid && device_uid->empty())
        device_uid.reset();

    auto lease = g_db.acquire();
    auto& c = lease.conn();
    maybe_reload(c);

    auto r = Query(c,
        "SELECT id, login, name, role, is_active, can_edit_threshold, password_hash, failed_logins, "
        "  (locked_until IS NOT NULL AND locked_until > UTC_TIMESTAMP()) AS locked, "
        "  TIMESTAMPDIFF(SECOND, UTC_TIMESTAMP(), locked_until) AS lock_left, "
        "  (last_failed_at IS NOT NULL AND "
        "   last_failed_at > DATE_SUB(UTC_TIMESTAMP(), INTERVAL ? MINUTE)) AS recent_fail "
        "FROM users WHERE login = ?")
        .i(g_cfg.login_lock_min).s(login).run();

    json fail_details = {{"login", login}, {"client", client}};
    if (!r.next())
    {
        crypto::verify_password_dummy(password);
        fail_details["reason"] = "unknown_login";
        audit(c, -1, "user.login_failed", fail_details);
        throw ApiError(API_BAD_LOGIN, "invalid login or password");
    }

    Principal p;
    p.user_id = r.get<int>("id");
    p.login = r.get<std::string>("login");
    p.name = r.get<std::string>("name");
    p.role = r.get<int>("role");
    p.client = client;
    p.can_edit_threshold = r.get<int>("can_edit_threshold") != 0;
    bool active = r.get<int>("is_active") != 0;
    auto hash = col_str(r, "password_hash");
    long long failed = r.get<long long>("failed_logins");
    bool locked = r.get<int>("locked") != 0;
    auto lock_left = col_int(r, "lock_left");
    bool recent_fail = r.get<int>("recent_fail") != 0;

    if (locked)
    {
        long long retry = lock_left ? std::max(1LL, *lock_left) : 60;
        throw ApiError(API_LOCKED, "too many failed attempts", std::string(), {{"retry_after", retry}});
    }

    bool ok = hash && crypto::verify_password(password, *hash);
    if (!hash)
        crypto::verify_password_dummy(password);
    if (!ok)
    {
        register_failure(c, p.user_id, failed, recent_fail);
        fail_details["reason"] = hash ? "bad_password" : "no_password_set";
        audit(c, p.user_id, "user.login_failed", fail_details);
        throw ApiError(API_BAD_LOGIN, "invalid login or password");
    }
    if (!active)
    {
        fail_details["reason"] = "inactive";
        audit(c, p.user_id, "user.login_failed", fail_details);
        throw ApiError(API_BAD_LOGIN, "invalid login or password");
    }
    if (!role_allows_client(p.role, client))
    {
        fail_details["reason"] = "client_not_allowed";
        audit(c, p.user_id, "user.login_failed", fail_details);
        throw ApiError(API_FORBIDDEN, "role is not allowed in this client");
    }

    Query(c, "UPDATE users SET failed_logins = 0, last_failed_at = NULL, locked_until = NULL WHERE id = ?")
        .i(p.user_id).exec();

    // Один токен на пользователя для каждого типа клиента: вход с Android
    // не выбивает того же человека из Viewer, но выбивает его прежний вход с Android.
    // Тот же device_uid — перезапуск того же устройства; другой или неизвестный — вход с другого
    // устройства: прежний токен получит -9 (побеждает последний вход).
    long long displaced = 0;
    {
        auto d = Query(c, "SELECT COUNT(*) AS n FROM auth_tokens "
                          "WHERE user_id = ? AND client = ? AND revoked_at IS NULL AND expires_at > UTC_TIMESTAMP() "
                          "  AND NOT (device_uid IS NOT NULL AND device_uid = ?)")
                     .i(p.user_id).s(client).s(device_uid.value_or("")).run();
        if (d.next())
            displaced = d.get<long long>("n");
    }
    Query(c,
        "UPDATE auth_tokens SET revoked_at = UTC_TIMESTAMP(), "
        "  revoke_reason = IF(device_uid IS NOT NULL AND device_uid = ?, 'relogin', 'displaced') "
        "WHERE user_id = ? AND client = ? AND revoked_at IS NULL")
        .s(device_uid.value_or("")).i(p.user_id).s(client).exec();

    std::string token = crypto::random_hex(32);
    long long ttl = std::min(token_ttl_seconds(client), static_cast<long long>(g_cfg.token_max_days) * 86400);
    Query(c, "INSERT INTO auth_tokens (token_hash, user_id, client, created_at, last_used_at, expires_at, device_uid) "
             "VALUES (UNHEX(?), ?, ?, UTC_TIMESTAMP(), UTC_TIMESTAMP(), DATE_ADD(UTC_TIMESTAMP(), INTERVAL ? SECOND), ?)")
        .s(crypto::blake2b256_hex(token)).i(p.user_id).s(client).i(ttl).s(device_uid).exec();

    json details = {{"client", client}};
    if (device_uid)
        details["device_uid"] = *device_uid;
    audit(c, p.user_id, "user.login", details);
    if (displaced > 0)
        audit(c, p.user_id, "user.displaced", details);

    return {
        {"status", API_OK},
        {"token", token},
        {"expires_in", ttl},
        {"user", user_block(p)},
        {"settings", settings_block(c, p)},
        {"server_time", applog::utc_now_iso()},
    };
}

// ---------------------------------------------------------------------------
// POST /api/user/ping   { token }
// ---------------------------------------------------------------------------
json h_user_ping(Request& req)
{
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    Principal p = authenticate(c, req.body);
    return {
        {"status", API_OK},
        {"expires_in", p.expires_in},
        {"user", user_block(p)},
        {"settings", settings_block(c, p)},
        {"server_time", applog::utc_now_iso()},
    };
}

// ---------------------------------------------------------------------------
// POST /api/user/logout   { token }
// ---------------------------------------------------------------------------
json h_user_logout(Request& req)
{
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    Principal p = authenticate(c, req.body);
    Query(c, "UPDATE auth_tokens SET revoked_at = UTC_TIMESTAMP(), revoke_reason = 'logout' WHERE token_hash = UNHEX(?)")
        .s(p.token_hash).exec();
    audit(c, p.user_id, "user.logout", {{"client", p.client}});
    return {{"status", API_OK}};
}
