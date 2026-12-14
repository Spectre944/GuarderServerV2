#pragma once
// Общие объявления сервера Guarder.
#include <atomic>

// Флаг остановки: выставляется по Ctrl+C / SIGTERM.
extern std::atomic<bool> g_stop;

// Фоновый поток обслуживания: чистка истёкших токенов (раз в час).
void maintenance_loop();
