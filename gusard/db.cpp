#include "db.h"

#include <stdexcept>

#include "log.h"

DbPool g_db;

void DbPool::init(const std::string& dsn, int size)
{
    dsn_ = dsn;
    slots_.resize(static_cast<size_t>(size));
}

void DbPool::ensure_alive(Slot& s)
{
    auto now = std::chrono::steady_clock::now();
    bool need_check = s.conn && (s.suspect || (now - s.last_used) > std::chrono::seconds(60));
    if (s.conn && s.conn->connected() && need_check)
    {
        // MySQL сам закрывает простаивающие соединения (wait_timeout):
        // перед использованием старого соединения проверяем его.
        try
        {
            nanodbc::just_execute(*s.conn, "SELECT 1");
        }
        catch (const std::exception&)
        {
            s.conn.reset();
        }
    }
    s.suspect = false;
    if (!s.conn || !s.conn->connected())
    {
        s.conn.reset();
        s.conn = std::make_unique<nanodbc::connection>(dsn_);
    }
}

DbPool::Lease DbPool::acquire()
{
    size_t slot = 0;
    bool reconnect = false;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        auto free_slot = [&]() -> bool {
            for (size_t i = 0; i < slots_.size(); ++i)
                if (!slots_[i].busy)
                {
                    slot = i;
                    return true;
                }
            return false;
        };
        if (!cv_.wait_for(lock, std::chrono::seconds(10), free_slot))
            throw std::runtime_error("database pool exhausted");
        slots_[slot].busy = true;
        reconnect = slots_[slot].reconnect;
        slots_[slot].reconnect = false;
    }
    try
    {
        // Drop stale handles outside the pool lock after a connection failure.
        if (reconnect)
            slots_[slot].conn.reset();
        ensure_alive(slots_[slot]);
    }
    catch (...)
    {
        release(slot, true, false);
        throw;
    }
    return Lease(this, slot);
}

void DbPool::mark_all_suspect()
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& s : slots_)
        s.reconnect = true;
}

void DbPool::release(size_t slot, bool bad, bool suspect)
{
    std::lock_guard<std::mutex> lock(mutex_);
    Slot& s = slots_[slot];
    if (bad)
        s.conn.reset();
    s.suspect = s.suspect || suspect;
    s.last_used = std::chrono::steady_clock::now();
    s.busy = false;
    cv_.notify_one();
}

DbPool::Lease::~Lease()
{
    if (pool_)
        pool_->release(slot_, bad_, std::uncaught_exceptions() > uncaught_);
}

nanodbc::connection& DbPool::Lease::conn()
{
    return *pool_->slots_[slot_].conn;
}

// ---------------------------------------------------------------------------

Query::Query(nanodbc::connection& c, const std::string& sql) : st_(c)
{
    nanodbc::prepare(st_, sql);
}

Query& Query::s(const std::string& v)
{
    strs_.push_back(v);
    st_.bind(idx_++, strs_.back().c_str());
    return *this;
}

Query& Query::s(const std::optional<std::string>& v)
{
    return v ? s(*v) : null();
}

Query& Query::i(long long v)
{
    ints_.push_back(v);
    st_.bind(idx_++, &ints_.back());
    return *this;
}

Query& Query::i(const std::optional<long long>& v)
{
    return v ? i(*v) : null();
}

Query& Query::d(double v)
{
    dbls_.push_back(v);
    st_.bind(idx_++, &dbls_.back());
    return *this;
}

Query& Query::d(const std::optional<double>& v)
{
    return v ? d(*v) : null();
}

Query& Query::null()
{
    st_.bind_null(idx_++);
    return *this;
}

nanodbc::result Query::run()
{
    return nanodbc::execute(st_);
}

long Query::exec()
{
    nanodbc::result r = nanodbc::execute(st_);
    return r.affected_rows();
}

std::optional<std::string> col_str(nanodbc::result& r, const char* name)
{
    // У некоторых драйверов is_null() верен только после get(): сначала читаем.
    std::string v = r.get<std::string>(name, std::string());
    if (r.is_null(name))
        return std::nullopt;
    return v;
}

std::optional<long long> col_int(nanodbc::result& r, const char* name)
{
    // У некоторых драйверов is_null() верен только после get(): сначала читаем.
    long long v = r.get<long long>(name, 0LL);
    if (r.is_null(name))
        return std::nullopt;
    return v;
}

std::optional<double> col_dbl(nanodbc::result& r, const char* name)
{
    // У некоторых драйверов is_null() верен только после get(): сначала читаем.
    double v = r.get<double>(name, 0.0);
    if (r.is_null(name))
        return std::nullopt;
    return v;
}

std::string sql_iso(const std::string& column)
{
    return "DATE_FORMAT(" + column + ", '%Y-%m-%dT%H:%i:%sZ')";
}
