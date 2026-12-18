// gusard — сервер Guarder.
//
// Запуск:
//   gusard.exe                         — запуск сервера с config.json из текущей папки
//   gusard.exe --config <путь>         — другой файл конфигурации
//   gusard.exe --set-password <логин>  — задать пароль пользователю (например, первому admin)
// Остановка: Ctrl+C.

#include "gusard.h"

#include <chrono>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "auth.h"
#include "civet/civetweb.h"
#ifdef _WIN32
#include <windows.h>
#endif
#include "config.h"
#include "crypto.h"
#include "db.h"
#include "handlers.h"
#include "log.h"

std::atomic<bool> g_stop{false};

static void on_signal(int)
{
    g_stop = true;
}

void maintenance_loop()
{
    auto next = std::chrono::steady_clock::now() + std::chrono::minutes(1);
    while (!g_stop)
    {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (std::chrono::steady_clock::now() < next)
            continue;
        next = std::chrono::steady_clock::now() + std::chrono::hours(1);
        try
        {
            auto lease = g_db.acquire();
            long n = Query(lease.conn(),
                "DELETE FROM auth_tokens WHERE expires_at < DATE_SUB(UTC_TIMESTAMP(), INTERVAL 1 DAY) "
                "OR (revoked_at < DATE_SUB(UTC_TIMESTAMP(), INTERVAL 1 DAY) "
                "    AND (revoke_reason IS NULL OR revoke_reason <> 'displaced'))").exec();
            if (n > 0)
                applog::info("maintenance: removed " + std::to_string(n) + " old tokens");
        }
        catch (const std::exception& e)
        {
            applog::error(std::string("maintenance: ") + e.what());
        }
    }
}

static int set_password(const std::string& login)
{
    std::string pw1, pw2;
    std::cout << "New password for '" << login << "' (at least 8 characters): " << std::flush;
    std::getline(std::cin, pw1);
    std::cout << "Repeat password: " << std::flush;
    std::getline(std::cin, pw2);
    if (!pw1.empty() && pw1.back() == '\r') pw1.pop_back();
    if (!pw2.empty() && pw2.back() == '\r') pw2.pop_back();
    if (pw1 != pw2)
    {
        std::cerr << "Passwords do not match\n";
        return 1;
    }
    if (pw1.size() < 8)
    {
        std::cerr << "Password is too short\n";
        return 1;
    }
    try
    {
        nanodbc::connection c(g_cfg.dsn);
        long n = Query(c, "UPDATE users SET password_hash = ?, failed_logins = 0, locked_until = NULL "
                          "WHERE login = ?")
                     .s(crypto::hash_password(pw1)).s(login).exec();
        if (n == 0)
        {
            std::cerr << "User not found: " << login << "\n";
            return 1;
        }
        auto r = Query(c, "SELECT id FROM users WHERE login = ?").s(login).run();
        r.next();
        long long uid = r.get<long long>(0);
        revoke_user_tokens(c, uid);
        audit(c, -1, "user.password_set_cli", {{"user_id", uid}});
        std::cout << "Password set for '" << login << "'\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << "Database error: " << e.what() << "\n";
        return 1;
    }
}

#ifdef _WIN32
// civetweb загружает OpenSSL по имени DLL, и Windows может взять чужую копию из System32
// или из PATH, несовместимую с парной DLL. Поэтому обе DLL заранее загружаются по полному пути
// из папки gusard.exe: дальше civetweb получит уже загруженные модули.
static bool preload_openssl()
{
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return true;  // путь не узнать — пусть грузит civetweb, он сообщит об ошибке
    std::filesystem::path dir = std::filesystem::path(exe).parent_path();

    // Без системного окна «точка входа не найдена»: ошибка уйдёт в журнал.
    UINT old_mode = SetErrorMode(SEM_FAILCRITICALERRORS);
    bool ok = true;
    for (const wchar_t* name : {L"libcrypto-3-x64.dll", L"libssl-3-x64.dll"})
    {
        std::filesystem::path full = dir / name;
        std::string shown = full.string();
        if (HMODULE already = GetModuleHandleW(name))
        {
            wchar_t p[MAX_PATH];
            std::error_code ec;
            if (GetModuleFileNameW(already, p, MAX_PATH) &&
                !std::filesystem::equivalent(std::filesystem::path(p), full, ec))
                applog::warn("another copy of OpenSSL is already loaded: " + std::filesystem::path(p).string());
        }
        if (!std::filesystem::is_regular_file(full))
        {
            applog::error("OpenSSL DLL not found next to gusard.exe: " + shown +
                          " (copy libssl-3-x64.dll and libcrypto-3-x64.dll from one OpenSSL 3.x x64 installation)");
            ok = false;
            break;
        }
        HMODULE h = LoadLibraryExW(full.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!h)
        {
            DWORD e = GetLastError();
            std::string why = e == ERROR_PROC_NOT_FOUND ? "libssl and libcrypto are from different OpenSSL versions"
                            : e == ERROR_BAD_EXE_FORMAT ? "not a 64-bit DLL"
                            : "Windows error " + std::to_string(e);
            applog::error("cannot load " + shown + ": " + why);
            ok = false;
            break;
        }
        if (std::wstring(name) == L"libcrypto-3-x64.dll")
        {
            using version_fn = const char* (*)(int);
            auto ver = reinterpret_cast<version_fn>(GetProcAddress(h, "OpenSSL_version"));
            applog::info("OpenSSL: " + shown + (ver ? std::string(", ") + ver(0) : std::string()));
        }
    }
    SetErrorMode(old_mode);
    return ok;
}
#endif

int main(int argc, char* argv[])
{
    std::string config_path = "config.json";
    std::string set_pw_login;
    for (int i = 1; i < argc; ++i)
    {
        std::string a = argv[i];
        if (a == "--config" && i + 1 < argc)
            config_path = argv[++i];
        else if (a == "--set-password" && i + 1 < argc)
            set_pw_login = argv[++i];
        else
        {
            std::cerr << "usage: gusard [--config config.json] [--set-password <login>]\n";
            return 2;
        }
    }

    std::string err;
    if (!load_config(config_path, err))
    {
        std::cerr << "Config error: " << err << "\n";
        return 1;
    }
    if (!set_pw_login.empty())
        return set_password(set_pw_login);

    applog::open(g_cfg.app_log_file);
    applog::info("gusard starting, config " + config_path);

#ifdef _WIN32
    // До подключения к БД: драйвер MySQL ODBC тоже использует OpenSSL и иначе первым загрузит
    // свою libcrypto-3-x64.dll другой версии, а наша libssl потом свяжется с ней и не загрузится.
    if (g_cfg.ports.find('s') != std::string::npos && !preload_openssl())
        return 1;
#endif

    g_db.init(g_cfg.dsn, g_cfg.db_pool_size);
    try
    {
        auto lease = g_db.acquire();
        auto& c = lease.conn();
        auto r = nanodbc::execute(c, "SELECT MAX(version) FROM schema_version");
        r.next();
        const int version = r.get<int>(0, 0);
        applog::info("database schema version " + std::to_string(version));
        if (version < 3) {
            applog::error("apply database migrations through db/003_measurements.sql before starting");
            return 1;
        }
        // Проверка кодировки: буква «Ї» в UTF-8 должна дойти до MySQL одним символом.
        // Иначе драйвер ODBC перекодирует строки (нужен ANSI-драйвер с CHARSET=utf8mb4).
        auto enc = Query(c, "SELECT CHAR_LENGTH(?)").s(std::string("\xD0\x87")).run();
        enc.next();
        if (enc.get<int>(0) != 1)
            applog::error("ODBC charset problem: Cyrillic text will be corrupted. "
                          "Use the MySQL ODBC ANSI driver with CHARSET=utf8mb4 in the DSN.");
        load_permissions(c);
    }
    catch (const std::exception& e)
    {
        applog::error(std::string("cannot use database: ") + e.what());
        return 1;
    }

    // Проверки до запуска civetweb: он сообщает об ошибке одной строкой, и не всегда понятно, о какой.
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        bool tls = g_cfg.ports.find('s') != std::string::npos;
        if (tls && !fs::is_regular_file(g_cfg.ssl_path, ec))
        {
            applog::error("certificate file not found: " + g_cfg.ssl_path +
                          " (ssl_path in config; certificate and private key in one PEM file)");
            return 1;
        }
        if (!g_cfg.web_root.empty() && !fs::is_directory(g_cfg.web_root, ec))
            applog::warn("web_root folder does not exist, Viewer will not be served: " + g_cfg.web_root);
        if (!g_cfg.error_log_file.empty())
        {
            fs::path dir = fs::path(g_cfg.error_log_file).parent_path();
            if (!dir.empty() && !fs::is_directory(dir, ec))
                applog::warn("folder for error_log_file does not exist, civetweb errors will be lost: " + dir.string());
        }
    }

    std::string threads = std::to_string(g_cfg.num_threads);
    std::vector<const char*> options = {
        "listening_ports", g_cfg.ports.c_str(),
        "num_threads", threads.c_str(),
        "request_timeout_ms", "30000",
    };
    if (g_cfg.ports.find('s') != std::string::npos)
    {
        options.push_back("ssl_certificate");
        options.push_back(g_cfg.ssl_path.c_str());
    }
    if (!g_cfg.web_root.empty())
    {
        options.push_back("document_root");
        options.push_back(g_cfg.web_root.c_str());
    }
    if (!g_cfg.error_log_file.empty())
    {
        options.push_back("error_log_file");
        options.push_back(g_cfg.error_log_file.c_str());
    }
    options.push_back(nullptr);

    mg_init_library(MG_FEATURES_TLS);
    mg_callbacks callbacks;
    std::memset(&callbacks, 0, sizeof(callbacks));
    char start_err[512] = {0};
    mg_error_data err_data;
    std::memset(&err_data, 0, sizeof(err_data));
    err_data.text = start_err;
    err_data.text_buffer_size = sizeof(start_err);
    mg_init_data init;
    std::memset(&init, 0, sizeof(init));
    init.callbacks = &callbacks;
    init.configuration_options = options.data();
    mg_context* ctx = mg_start2(&init, &err_data);
    if (!ctx)
    {
        std::string why = start_err[0] ? start_err : "unknown reason";
        applog::error("cannot start HTTP server: " + why);
        if (why.find("cannot load") != std::string::npos)
            applog::error("OpenSSL DLLs are needed next to gusard.exe: libssl-3-x64.dll and libcrypto-3-x64.dll "
                          "(OpenSSL 3.x for Windows x64)");
        return 1;
    }
    register_routes(ctx);
    applog::info("listening on " + g_cfg.ports);

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    std::thread writer(run_measurement_writer);
    std::thread maint(maintenance_loop);
    while (!g_stop)
        std::this_thread::sleep_for(std::chrono::milliseconds(200));

    applog::info("stopping");
    mg_stop(ctx);
    stop_measurement_writer();
    writer.join();
    maint.join();
    mg_exit_library();
    return 0;
}
