#pragma once
#include <string>

// Параметры из config.json. Пример со всеми ключами — config.example.json в корне репозитория.
struct Config
{
    std::string dsn;
    std::string web_root;
    std::string ssl_path;
    std::string error_log_file;     // журнал civetweb
    std::string app_log_file;       // журнал сервера
    std::string ports = "8443s";
    std::string device_timezone = "Europe/Kyiv";

    int num_threads = 32;
    int db_pool_size = 8;
    long long max_body_bytes = 1024 * 1024;

    int token_ttl_android_h = 12;
    int token_ttl_admin_h = 12;
    int token_ttl_web_min = 30;
    int token_max_days = 7;

    int login_max_failures = 5;
    int login_lock_min = 15;

    int device_utc_offset_minutes = 9999; // unset: reject event uploads until configured
    int upload_window_h = 24;
    int retention_days = 1096;
};

extern Config g_cfg;

// Читает config.json. При ошибке возвращает false и текст ошибки в err.
bool load_config(const std::string& path, std::string& err);

// Срок жизни токена в секундах для типа клиента ("android", "admin", "web").
long long token_ttl_seconds(const std::string& client);
