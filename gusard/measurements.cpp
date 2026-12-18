#include "handlers.h"
#include "upload_fields.h"
#include "auth.h"
#include "db.h"
#include "log.h"
#include <chrono>
#include <condition_variable>
#include <list>
#include <mutex>
#include <set>

namespace {
using namespace upload_fields;
using Key = std::pair<int, std::string>; // session, UTC second
struct Point {
    Key key;
    int device;
    std::optional<double> lat, lon;
    double der, dose;
    long long acc, battery, alarm, state, units, radiation;
};

constexpr size_t capacity = 10000;
constexpr size_t batchSize = 500;
std::mutex gate;
std::condition_variable wake;
std::list<Point> queue;
std::set<Key> pending; // includes the batch in flight until MySQL confirms it
bool stopping = false;

std::optional<double> coordinate(const json& item, const char* field, int limit)
{
    valid(item.contains(field), field, "missing coordinate");
    if (item[field].is_null()) return std::nullopt;
    valid(item[field].is_number(), field, "expected number or null");
    double x = item[field].get<double>();
    valid(x >= -limit && x <= limit, field, "coordinate out of range");
    return x;
}

Point parse(const json& item, int session)
{
    valid(item.is_object(), "measurements", "expected object");
    auto t = req_str(item, "timestamp", 20);
    valid(t.size() == 20 && t.back() == 'Z', "timestamp", "expected UTC YYYY-MM-DDThh:mm:ssZ");
    t = calendarTime(t.substr(0, 19), "timestamp");
    t[10] = ' ';
    auto lat = coordinate(item, "lat", 90), lon = coordinate(item, "lon", 180);
    valid(bool(lat) == bool(lon), "lon", "incomplete GPS pair");
    return {{session, t}, 0, lat, lon, reading(item, "der"), reading(item, "dose"),
            integer(item, "acc_time", 4294967295LL), integer(item, "battery_percent", 100),
            integer(item, "alarm_triggered", 255), integer(item, "state", 255),
            integer(item, "units", 127), integer(item, "rad_type", 127)};
}

void insertBatch(const std::list<Point>& batch)
{
    auto lease = g_db.acquire();
    std::string sql = "INSERT INTO measurements(session_id,device_id,`timestamp`,lat,lon,"
        "DER,dose,acc_time,battery_percent,alarm_triggered,state,units,rad_type,received_at) VALUES ";
    for (size_t i = 0; i < batch.size(); ++i)
        sql += std::string(i ? "," : "") + "(?,?,?,?,?,?,?,?,?,?,?,?,?,UTC_TIMESTAMP())";
    // A retry after a lost commit acknowledgement must not replace the original point.
    Query q(lease.conn(), sql + " ON DUPLICATE KEY UPDATE id=id");
    for (const auto& p : batch)
        q.i(p.key.first).i(p.device).s(p.key.second).d(p.lat).d(p.lon).d(p.der).d(p.dose)
            .i(p.acc).i(p.battery).i(p.alarm).i(p.state).i(p.units).i(p.radiation);
    q.exec();
}
} // namespace

json h_measurements_upload(Request& req)
{
    const auto& b = req.body;
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    auto user = authenticate(c, b);
    require(user, "data.upload");
    if (user.client != "android") throw ApiError(API_FORBIDDEN, "android required");
    int sid = static_cast<int>(integer(b, "session_id", 2147483647));
    auto secret = req_str(b, "session_token", 20);
    valid(b.contains("measurements") && b["measurements"].is_array() && !b["measurements"].empty(),
          "measurements", "expected nonempty array");
    const auto& items = b["measurements"];
    if (items.size() > batchSize)
        throw ApiError(API_TOO_LARGE, "maximum 500 measurements", "measurements");

    std::list<Point> points;
    std::set<Key> keys;
    for (const auto& item : items) {
        auto point = parse(item, sid);
        if (keys.insert(point.key).second) points.push_back(std::move(point));
    }

    // Serialize admission with session/end and other uploads for this session.
    nanodbc::transaction tx(c);
    auto row = Query(c, "SELECT device_id,user_id,status,CAST(session_uid AS CHAR) AS secret "
        "FROM sessions WHERE id=? FOR UPDATE").i(sid).run();
    if (!row.next()) throw ApiError(API_SESSION_CLOSED, "unknown session");
    if (row.get<int>("user_id") != user.user_id || row.get<std::string>("secret") != secret)
        throw ApiError(API_SESSION_FOREIGN, "session token mismatch");
    if (row.get<std::string>("status") != "active")
        throw ApiError(API_SESSION_CLOSED, "session closed");
    int device = row.get<int>("device_id");

    // Snapshot pending first. A concurrent flush can only move keys into the DB.
    {
        std::lock_guard<std::mutex> lock(gate);
        for (const auto& p : points)
            if (pending.count(p.key)) keys.erase(p.key);
    }
    if (!keys.empty()) {
        std::string sql = "SELECT DATE_FORMAT(`timestamp`,'%Y-%m-%d %H:%i:%s') AS stamp "
                          "FROM measurements WHERE session_id=? AND `timestamp` IN (?";
        for (size_t i = 1; i < keys.size(); ++i) sql += ",?";
        Query q(c, sql + ")");
        q.i(sid);
        for (const auto& k : keys) q.s(k.second);
        auto stored = q.run();
        while (stored.next()) keys.erase({sid, stored.get<std::string>("stamp")});
    }
    points.remove_if([&](const Point& p) { return !keys.count(p.key); });
    for (auto& p : points) p.device = device;
    size_t accepted = points.size();
    {
        std::lock_guard<std::mutex> lock(gate);
        if (stopping || pending.size() + accepted > capacity)
            throw ApiError(API_INTERNAL, "measurement queue busy, retry later");
        pending.merge(keys);
        queue.splice(queue.end(), points);
    }
    tx.commit();
    if (accepted) wake.notify_one();
    return {{"status", 0}, {"accepted", accepted}, {"duplicate_count", items.size() - accepted}};
}

void stop_measurement_writer()
{
    std::lock_guard<std::mutex> lock(gate);
    stopping = true;
    wake.notify_one();
}

void run_measurement_writer()
{
    std::unique_lock<std::mutex> lock(gate);
    while (!stopping || !queue.empty()) {
        wake.wait_for(lock, std::chrono::seconds(1), [] { return stopping || queue.size() >= batchSize; });
        if (queue.empty()) continue;
        std::list<Point> batch;
        while (!queue.empty() && batch.size() < batchSize)
            batch.splice(batch.end(), queue, queue.begin());
        lock.unlock();
        try {
            insertBatch(batch);
        } catch (const std::exception& e) {
            applog::error(std::string("measurement write failed: ") + e.what());
            lock.lock();
            queue.splice(queue.begin(), batch);
            if (stopping) {
                applog::error("shutdown with unsaved measurements: " + std::to_string(queue.size()));
                return;
            }
            wake.wait_for(lock, std::chrono::seconds(1), [] { return stopping; });
            continue;
        }
        lock.lock();
        for (const auto& p : batch) pending.erase(p.key);
    }
}
