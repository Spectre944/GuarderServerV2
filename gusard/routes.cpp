// Таблица маршрутов API.
#include "handlers.h"

struct Route
{
    const char* path;
    Handler handler;
};

static const Route kRoutes[] = {
    {"/api/user/login", h_user_login},
    {"/api/user/logout", h_user_logout},
    {"/api/user/ping", h_user_ping},
    {"/api/user/list", h_user_list},
    {"/api/user/directory", h_user_directory},
    {"/api/user/create", h_user_create},
    {"/api/user/edit", h_user_edit},

    {"/api/device/status", h_device_status},
    {"/api/device/list", h_device_list},
    {"/api/device/add", h_device_add},
    {"/api/device/edit", h_device_edit},

    {"/api/session/open", h_session_open},
    {"/api/session/end", h_session_end},
    {"/api/session/force_close", h_session_force_close},
    {"/api/session/flash_cleared", h_session_flash_cleared},
    {"/api/measurements/upload", h_measurements_upload},
    {"/api/events/upload", h_events_upload},
    {"/api/session/attach", h_session_attach},
    {"/api/session/list", h_session_list},
};

void register_routes(mg_context* ctx)
{
    register_api_fallback(ctx);
    for (const Route& r : kRoutes)
        register_api(ctx, r.path, r.handler);
}
