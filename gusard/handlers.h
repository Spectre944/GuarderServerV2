#pragma once
// Обработчики эндпоинтов API. Таблица маршрутов — routes.cpp.
#include "http.h"

// auth.cpp
json h_user_login(Request& r);
json h_user_logout(Request& r);
json h_user_ping(Request& r);

// users.cpp
json h_user_list(Request& r);
json h_user_directory(Request& r);
json h_user_create(Request& r);
json h_user_edit(Request& r);

// devices.cpp
json h_device_status(Request& r);
json h_device_list(Request& r);
json h_device_add(Request& r);
json h_device_edit(Request& r);

// sessions.cpp
json h_session_open(Request& r);
json h_session_end(Request& r);
json h_session_force_close(Request& r);
json h_session_flash_cleared(Request& r);
json h_events_upload(Request& r);
json h_measurements_upload(Request& r);
void run_measurement_writer();
void stop_measurement_writer();
json h_session_attach(Request& r);
json h_session_list(Request& r);

// Регистрирует все маршруты /api/*.
struct mg_context;
void register_routes(mg_context* ctx);
