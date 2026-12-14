#include "http.h"

#include <cstring>

#include "config.h"
#include "db.h"
#include "log.h"
#include "nano/nanodbc.h"

static void send_json(mg_connection* conn, int http_status, const json& body)
{
    std::string s = body.dump(-1, ' ', false, json::error_handler_t::replace);
    mg_response_header_start(conn, http_status);
    mg_response_header_add(conn, "Content-Type", "application/json; charset=utf-8", -1);
    mg_response_header_add(conn, "Cache-Control", "no-store", -1);
    std::string len = std::to_string(s.size());
    mg_response_header_add(conn, "Content-Length", len.c_str(), -1);
    mg_response_header_send(conn);
    mg_write(conn, s.data(), s.size());
}

static json error_body(int code, const std::string& message, const std::string& field = std::string(),
                       const json& extra = json::object())
{
    json b = {{"status", code}, {"message", message}};
    if (!field.empty())
        b["field"] = field;
    for (auto it = extra.begin(); it != extra.end(); ++it)
        b[it.key()] = it.value();
    return b;
}

// Читает тело целиком по Content-Length (или до конца при chunked), не больше max_body_bytes.
// Возвращает false, если тело больше лимита.
static bool read_body(mg_connection* conn, std::string& out)
{
    const mg_request_info* ri = mg_get_request_info(conn);
    long long limit = g_cfg.max_body_bytes;
    long long expected = ri->content_length;
    if (expected > limit)
        return false;
    out.clear();
    if (expected >= 0)
        out.reserve(static_cast<size_t>(expected));
    char buf[16384];
    for (;;)
    {
        int n = mg_read(conn, buf, sizeof(buf));
        if (n <= 0)
            break;
        out.append(buf, static_cast<size_t>(n));
        if (static_cast<long long>(out.size()) > limit)
            return false;
    }
    return true;
}

static int dispatch(mg_connection* conn, void* cbdata)
{
    Handler h = reinterpret_cast<Handler>(cbdata);
    const mg_request_info* ri = mg_get_request_info(conn);
    std::string path = ri->local_uri ? ri->local_uri : "";

    if (std::strcmp(ri->request_method, "POST") != 0)
    {
        send_json(conn, 405, error_body(API_BAD_REQUEST, "only POST is allowed"));
        return 1;
    }

    Request req;
    req.conn = conn;
    req.path = path;
    std::string raw;
    if (!read_body(conn, raw))
    {
        send_json(conn, 200, error_body(API_TOO_LARGE, "request body too large"));
        return 1;
    }
    try
    {
        req.body = raw.empty() ? json::object() : json::parse(raw);
        if (!req.body.is_object())
            throw ApiError(API_BAD_REQUEST, "body must be a JSON object");
        json resp = h(req);
        if (!resp.contains("status"))
            resp["status"] = API_OK;
        send_json(conn, 200, resp);
    }
    catch (const ApiError& e)
    {
        send_json(conn, 200, error_body(e.code, e.what(), e.field, e.extra));
    }
    catch (const json::parse_error&)
    {
        send_json(conn, 200, error_body(API_BAD_REQUEST, "invalid JSON"));
    }
    catch (const json::exception& e)
    {
        send_json(conn, 200, error_body(API_BAD_REQUEST, e.what()));
    }
    catch (const nanodbc::database_error& e)
    {
        if (e.state().rfind("08", 0) == 0)
            g_db.mark_all_suspect();
        applog::error(path + ": database error: " + e.what());
        send_json(conn, 200, error_body(API_INTERNAL, "database error"));
    }
    catch (const std::exception& e)
    {
        applog::error(path + ": " + e.what());
        send_json(conn, 200, error_body(API_INTERNAL, "internal error"));
    }
    return 1;
}

static int unknown_api(mg_connection* conn, void*)
{
    send_json(conn, 404, error_body(API_BAD_REQUEST, "unknown endpoint"));
    return 1;
}

void register_api(mg_context* ctx, const char* path, Handler h)
{
    mg_set_request_handler(ctx, path, dispatch, reinterpret_cast<void*>(h));
}

void register_api_fallback(mg_context* ctx)
{
    // civetweb выбирает самый длинный совпавший путь, поэтому конкретные
    // обработчики сработают раньше этого.
    mg_set_request_handler(ctx, "/api", unknown_api, nullptr);
}

// ---------------------------------------------------------------------------

std::string req_str(const json& b, const char* key, size_t max_len)
{
    auto v = opt_str(b, key, max_len);
    if (!v)
        throw ApiError(API_BAD_REQUEST, std::string("missing field: ") + key, key);
    return *v;
}

std::optional<std::string> opt_str(const json& b, const char* key, size_t max_len)
{
    if (!b.contains(key) || b[key].is_null())
        return std::nullopt;
    if (!b[key].is_string())
        throw ApiError(API_BAD_REQUEST, std::string("field must be a string: ") + key, key);
    std::string v = b[key].get<std::string>();
    if (v.size() > max_len)
        throw ApiError(API_BAD_REQUEST, std::string("field too long: ") + key, key);
    return v;
}

long long req_int(const json& b, const char* key)
{
    auto v = opt_int(b, key);
    if (!v)
        throw ApiError(API_BAD_REQUEST, std::string("missing field: ") + key, key);
    return *v;
}

std::optional<long long> opt_int(const json& b, const char* key)
{
    if (!b.contains(key) || b[key].is_null())
        return std::nullopt;
    if (!b[key].is_number_integer())
        throw ApiError(API_BAD_REQUEST, std::string("field must be an integer: ") + key, key);
    return b[key].get<long long>();
}

std::optional<bool> opt_bool(const json& b, const char* key)
{
    if (!b.contains(key) || b[key].is_null())
        return std::nullopt;
    if (b[key].is_boolean())
        return b[key].get<bool>();
    if (b[key].is_number_integer())
        return b[key].get<long long>() != 0;
    throw ApiError(API_BAD_REQUEST, std::string("field must be a boolean: ") + key, key);
}
