#pragma once
// Пул соединений с MySQL (через ODBC/nanodbc) и помощник для запросов с параметрами.
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "nano/nanodbc.h"

class DbPool
{
public:
    void init(const std::string& dsn, int size);

    // Соединение, взятое из пула. Возвращается в пул в деструкторе.
    // После ошибки БД вызовите invalidate(): соединение будет переоткрыто.
    class Lease
    {
    public:
        Lease(DbPool* pool, size_t slot)
            : pool_(pool), slot_(slot), uncaught_(std::uncaught_exceptions()) {}
        Lease(Lease&& o) noexcept
            : pool_(o.pool_), slot_(o.slot_), bad_(o.bad_), uncaught_(o.uncaught_) { o.pool_ = nullptr; }
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        ~Lease();
        nanodbc::connection& conn();
        void invalidate() { bad_ = true; }

    private:
        DbPool* pool_;
        size_t slot_;
        bool bad_ = false;
        int uncaught_;   // если соединение отдаётся во время исключения, его проверят перед следующим использованием
    };

    // Берёт свободное соединение; ждёт до 10 с, затем бросает std::runtime_error.
    Lease acquire();

    // После ошибки связи с БД (SQLSTATE 08xxx) все соединения проверяются перед
    // следующим использованием: если MySQL перезапустился, мёртвыми будут все.
    void mark_all_suspect();

private:
    friend class Lease;
    struct Slot
    {
        std::unique_ptr<nanodbc::connection> conn;
        std::chrono::steady_clock::time_point last_used;
        bool busy = false;
        bool reconnect = false; // protected by mutex_, including while busy
        bool suspect = false;   // последнее использование закончилось исключением
    };
    void release(size_t slot, bool bad, bool suspect);
    void ensure_alive(Slot& s);

    std::string dsn_;
    std::vector<Slot> slots_;
    std::mutex mutex_;
    std::condition_variable cv_;
};

extern DbPool g_db;

// Запрос с параметрами. Хранит значения параметров до выполнения,
// поэтому их можно передавать временными объектами.
//   auto r = Query(c, "SELECT id FROM users WHERE login = ?").s(login).run();
class Query
{
public:
    Query(nanodbc::connection& c, const std::string& sql);

    Query& s(const std::string& v);
    Query& s(const std::optional<std::string>& v);
    Query& i(long long v);
    Query& i(const std::optional<long long>& v);
    Query& d(double v);
    Query& d(const std::optional<double>& v);
    Query& null();

    nanodbc::result run();
    // Выполняет запрос без результата и возвращает число изменённых строк.
    long exec();

private:
    nanodbc::statement st_;
    short idx_ = 0;
    std::deque<std::string> strs_;
    std::deque<long long> ints_;
    std::deque<double> dbls_;
};

// Значение столбца или nullopt, если NULL.
std::optional<std::string> col_str(nanodbc::result& r, const char* name);
std::optional<long long> col_int(nanodbc::result& r, const char* name);
std::optional<double> col_dbl(nanodbc::result& r, const char* name);

// SQL-выражение: DATETIME (UTC) в строку ISO 8601 «2026-12-14T08:00:00Z».
std::string sql_iso(const std::string& column);
