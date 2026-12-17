#include "config.h"

#include <fstream>

#include "nlohmann/json.hpp"

using json = nlohmann::json;

Config g_cfg;

template <class T>
static void opt(const json& j, const char* key, T& out)
{
    if (j.contains(key) && !j[key].is_null())
        out = j[key].get<T>();
}

bool load_config(const std::string& path, std::string& err)
{
    std::ifstream f(path);
    if (!f.is_open())
    {
        err = "cannot open " + path;
        return false;
    }
    try
    {
        json j = json::parse(f);
        Config c;
        c.dsn = j.at("dsn").get<std::string>();
        opt(j, "web_root", c.web_root);
        opt(j, "ssl_path", c.ssl_path);
        opt(j, "error_log_file", c.error_log_file);
        opt(j, "app_log_file", c.app_log_file);
        opt(j, "ports", c.ports);
        opt(j, "device_timezone", c.device_timezone);
        if (j.contains("device_utc_offset_minutes") && !j["device_utc_offset_minutes"].is_null()) {
            const auto& offset = j["device_utc_offset_minutes"];
            if (!offset.is_number_integer() || offset.get<double>() < -840 || offset.get<double>() > 840)
                throw std::runtime_error("device_utc_offset_minutes must be an integer in -840..840");
            c.device_utc_offset_minutes = offset.get<int>();
        }
        opt(j, "num_threads", c.num_threads);
        opt(j, "db_pool_size", c.db_pool_size);
        opt(j, "max_body_bytes", c.max_body_bytes);
        opt(j, "token_ttl_android_h", c.token_ttl_android_h);
        opt(j, "token_ttl_admin_h", c.token_ttl_admin_h);
        opt(j, "token_ttl_web_min", c.token_ttl_web_min);
        opt(j, "token_max_days", c.token_max_days);
        opt(j, "login_max_failures", c.login_max_failures);
        opt(j, "login_lock_min", c.login_lock_min);
        opt(j, "upload_window_h", c.upload_window_h);
        opt(j, "retention_days", c.retention_days);
        if (c.num_threads < 4)
            c.num_threads = 4;
        if (c.db_pool_size < 1)
            c.db_pool_size = 1;
        g_cfg = c;
        return true;
    }
    catch (const std::exception& e)
    {
        err = std::string("config.json: ") + e.what();
    }
    return false;
}

long long token_ttl_seconds(const std::string& client)
{
    if (client == "web")
        return static_cast<long long>(g_cfg.token_ttl_web_min) * 60;
    if (client == "android")
        return static_cast<long long>(g_cfg.token_ttl_android_h) * 3600;
    return static_cast<long long>(g_cfg.token_ttl_admin_h) * 3600;
}
