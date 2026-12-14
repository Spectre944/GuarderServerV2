#pragma once
// Токены пользователей, права ролей и вход.
#include <string>

#include "http.h"
#include "nano/nanodbc.h"

struct Principal
{
    int user_id = 0;
    std::string login;
    std::string name;
    int role = -1;
    std::string client;          // android | admin | web
    bool can_edit_threshold = false;
    std::string token_hash;      // hex BLAKE2b-256
    long long expires_in = 0;    // секунд до истечения токена
};

// Загружает роли и права из БД. Вызывается при старте; дальше кэш
// обновляется сам не чаще раза в минуту.
void load_permissions(nanodbc::connection& c);
bool has_permission(int role, const std::string& perm);
bool role_allows_client(int role, const std::string& client);

// Проверяет токен из поля "token" тела запроса и продлевает его.
// Бросает ApiError(-2), если токен недействителен.
Principal authenticate(nanodbc::connection& c, const json& body);

// Бросает ApiError(-3), если у роли нет права.
void require(const Principal& p, const std::string& perm);

// Отзывает все действующие токены пользователя (смена пароля, деактивация, смена роли).
void revoke_user_tokens(nanodbc::connection& c, long long user_id);

// Запись в audit_log. actor_id < 0 — без автора.
void audit(nanodbc::connection& c, long long actor_id, const std::string& action,
           const json& details = json::object(), long long session_id = -1, long long device_id = -1);

// Блок settings для ответов user/login и user/ping.
json settings_block(nanodbc::connection& c, const Principal& p);

// Обработчики.
json h_user_login(Request& r);
json h_user_logout(Request& r);
json h_user_ping(Request& r);
