#pragma once
#include <string>

// Журнал сервера: строки с временем UTC в файл (app_log_file) и в консоль.
// Токены и пароли в журнал не пишутся никогда.
namespace applog
{
void open(const std::string& path);
void info(const std::string& msg);
void warn(const std::string& msg);
void error(const std::string& msg);

// Текущее время UTC в формате ISO 8601: 2026-12-14T08:00:00Z
std::string utc_now_iso();
}
