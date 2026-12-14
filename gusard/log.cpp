#include "log.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <iostream>
#include <mutex>

namespace applog
{
static std::mutex g_mutex;
static std::ofstream g_file;

std::string utc_now_iso()
{
    std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

void open(const std::string& path)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!path.empty())
        g_file.open(path, std::ios::app);
}

static void write(const char* level, const std::string& msg)
{
    std::string line = utc_now_iso() + " " + level + " " + msg + "\n";
    std::lock_guard<std::mutex> lock(g_mutex);
    std::cout << line << std::flush;
    if (g_file.is_open())
        g_file << line << std::flush;
}

void info(const std::string& msg) { write("INFO ", msg); }
void warn(const std::string& msg) { write("WARN ", msg); }
void error(const std::string& msg) { write("ERROR", msg); }
}
