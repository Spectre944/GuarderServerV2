#pragma once
// Общая обработка HTTP-запросов API: чтение тела, разбор JSON, ответы и ошибки.
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "civet/civetweb.h"
#include "nlohmann/json.hpp"

using json = nlohmann::json;

// Коды ответа API (поле "status"). Единая таблица — раздел «Коды ответов» описания сервера.
enum ApiCode
{
    API_OK = 0,
    API_INTERNAL = -1,          // внутренняя ошибка сервера или БД; клиент повторяет
    API_BAD_TOKEN = -2,         // токен недействителен или истёк
    API_FORBIDDEN = -3,         // нет права; при входе — роль не допущена в этот клиент
    API_DEVICE_NOT_FOUND = -4,
    API_CONFIRM_OTHER_DEVICE = -5,
    API_CONFIRM_TAKEOVER = -6,
    API_BAD_LOGIN = -7,         // неверный логин/пароль или пользователь деактивирован
    API_SESSION_EXISTS = -8,
    API_DISPLACED = -9,         // вошли с этого логина на другом устройстве; не входить заново молча
    API_END_FORBIDDEN = -10,
    API_USER_HAS_SESSION = -11,
    API_DEVICE_BUSY = -12,
    API_LIVE_TOO_OLD = -13,
    API_SESSION_CLOSED = -14,
    API_SESSION_FOREIGN = -15,
    API_BAD_REQUEST = -16,      // не JSON, нет поля, неверный тип или значение
    API_NOT_ISSUED = -17,
    API_LOCKED = -18,           // слишком много неудачных попыток входа
    API_NOT_FOUND = -19,
    API_MAINTENANCE = -20,
    API_TOO_LARGE = -21,
};

// Ошибка API: обработчик бросает её, общий код превращает в ответ {"status": code, ...}.
struct ApiError : std::runtime_error
{
    int code;
    std::string field;
    json extra;
    ApiError(int c, const std::string& msg, const std::string& f = std::string(), json ex = json::object())
        : std::runtime_error(msg), code(c), field(f), extra(std::move(ex)) {}
};

struct Request
{
    mg_connection* conn = nullptr;
    std::string path;
    json body;
};

// Обработчик возвращает тело ответа; "status": 0 добавляется сам, если его нет.
using Handler = json (*)(Request&);

// Регистрирует обработчик пути в civetweb.
void register_api(mg_context* ctx, const char* path, Handler h);
// Регистрирует ответ -16 для неизвестных /api/*.
void register_api_fallback(mg_context* ctx);

// Чтение полей тела с проверкой типа. При ошибке — ApiError(-16) с именем поля.
std::string req_str(const json& b, const char* key, size_t max_len = 255);
std::optional<std::string> opt_str(const json& b, const char* key, size_t max_len = 255);
long long req_int(const json& b, const char* key);
std::optional<long long> opt_int(const json& b, const char* key);
std::optional<bool> opt_bool(const json& b, const char* key);

// Строка или null в JSON.
inline json js(const std::optional<std::string>& v) { return v ? json(*v) : json(nullptr); }
inline json js(const std::optional<long long>& v) { return v ? json(*v) : json(nullptr); }
inline json js(const std::optional<double>& v) { return v ? json(*v) : json(nullptr); }
