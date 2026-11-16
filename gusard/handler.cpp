#include "gusard.h"

#include <string>
#include <random>

#include <string>
#include <random>

std::string generate_secure_token(int length = 48)
{
    // thread_local гарантирует безопасность в многопоточности и высокую скорость
    thread_local std::random_device rd;
    thread_local std::mt19937_64 gen(rd()); // Или оставляем random_device напрямую, но с умом

    // Набор символов (включает цифры, строчные, заглавные и дефис)
    const char allowed_chars[] = "0123456789abcdef-ABCDEF";
    std::uniform_int_distribution<int> dist(0, 22); 
    std::string token;
    token.reserve(length);

    for (int i = 0; i < length; ++i) 
    {
        token.push_back(allowed_chars[dist(gen)]); // Или dist(rd)
    }

    return token;
}

inline void sendjson(struct mg_connection* conn, const char* data)
{
    int len = (int)strlen(data);
    mg_send_http_ok(conn, "application/json", len);
    mg_write(conn, data, len);
}

inline std::string readpost(struct mg_connection* conn)
{
    std::string data;
    data.resize(4096 * 4);
    int len = mg_read(conn, data.data(), data.size());
    if (len <= 0)
        return "";
    data.resize(len);
    return data;
}

/*
{
"user":"user_login",
"password":"user_password"
}
*/
int user_login(struct mg_connection* conn, void* ignored)
{
    std::string js = readpost(conn);
    if (js == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    try
    {
        json rs = json::parse(js);
        std::string user = rs["user"];
        std::string password = rs["password"];
        TsUserInfo tmp;
        std::string answ = "";
        auto it = m_cashe.get_by_name(user);
        //        if rules one user-one login and no multiple users om one logib

        if (it)//always logged in unrem if rules ne user-one login and only one iser can work under
        {
            if (it->psw == password)
            {
                std::string answ = "{\"status\":1,\"token\":\"" + it->token + "\"}";
                sendjson(conn, answ.c_str());
                return 1;
            }
            sendjson(conn, "{\"status\":-3}");
            return 1;
        }

        nanodbc::connection db(dsn);
        nanodbc::statement stmt(db);
        nanodbc::prepare(stmt, "CALL login_user(CAST(? AS CHAR CHARACTER SET utf8mb4))");
        stmt.bind(0, js.c_str());
        nanodbc::result res = execute(stmt);
        if (res.next())
        {
            int status = res.get<int>("status");
            if (status == 0)
            {
                tmp.token = generate_secure_token();
                tmp.id = res.get<uint32_t>("id");
                tmp.role = res.get<int>("role");
                tmp.uname = user;
                tmp.psw = password;

                if (m_cashe.put(tmp))
                    answ = "{\"status\":0,\"token\":\"" + tmp.token + "\"}";
                else
                    answ = "{\"status\":-5,}";
                sendjson(conn, answ.c_str());
                return 1;
            }
            answ = "{\"status\":" + std::to_string(status) + "}";
            sendjson(conn, answ.c_str());
            return 1;
        }
    }
    catch (...)
    {
    }
    sendjson(conn, "{\"status\":-7}");
    return 1;
}

/*
{
"user":"user_login",
"password":"user_password"
}
*/
int user_id_token(struct mg_connection* conn, void* ignored)
{
    std::string js = readpost(conn);
    if (js == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    try
    {
        json rs = json::parse(js);
        std::string user = rs["user"].get<std::string>();
        std::string passw = rs["password"].get<std::string>();
        auto it = m_cashe.get_by_name(user);
        std::string answ = "";
        if (it->psw == passw)
        {
            answ = "{\"status\":0,\"token\":" + it->token + "}";
            sendjson(conn,answ.c_str());
            return 1;
        }
        sendjson(conn, "{\"status\":-3}");
        return 1;
    }
    catch (...)
    {
    }
    sendjson(conn, "{\"status\":-5}");
    return 1;
}

/*
{
    "token":"admin_token",
    "login":"user_login",
    "password":"user_password"
    "name":"user_name",
    "role":"1,2",
    "phone":"user_phone",
    "email":"user_email"

    }
*/

int user_create(struct mg_connection* conn, void* ignored)
{
    std::string js = readpost(conn);
    if (js == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    try
    {
        json rs = json::parse(js);
        std::string token = rs["token"].get<std::string>();
        TsUserInfo tmp;
        auto it = m_cashe.get_by_token(token);
        if (!it)//invalid token
        {
            sendjson(conn, "{\"status\":-3}");
            return 1;
        }
        //        outuser(it);
        if (it->role != 0)//only admin can create users
        {
            sendjson(conn, "{\"status\":-5}");
            return 1;
        }
        nanodbc::connection db(dsn);
        nanodbc::statement stmt(db);
        nanodbc::prepare(stmt, "CALL create_user(CAST(? AS CHAR CHARACTER SET utf8mb4))");
        stmt.bind(0, js.c_str());
        nanodbc::result res = execute(stmt);
        if (res.next())
        {
            int status = res.get<int>("status");
            if (status == 0)
            {
                tmp.id = res.get<int>("id");
                tmp.token = generate_secure_token();
                tmp.role = res.get<int>("role");
                tmp.uname = rs["login"].get<std::string>();
                tmp.psw = rs["password"].get<std::string>();
                std::string str = "";
                if (m_cashe.put(tmp))
                    str = "{\"status\":0,\"token\":\"" + tmp.token + "\"}";
                else
                    str = "{\"status\":-7}";
                sendjson(conn, str.c_str());
                return 1;
            }
            else
            {
                sendjson(conn, "{\"status\":-9}");
                return 1;
            }
        }

    }
    catch(...)
    {
    
    }
    return 1;
}
//only token in post
int user_logout(struct mg_connection* conn, void* ignored)
{
    std::string token = readpost(conn);
    if (token == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    if (m_cashe.remove_by_token(token))
        sendjson(conn, "{\"status\":0}");
    else
        sendjson(conn, "{\"status\":-3}");
    return 1;
}

//only token in post
int user_list(struct mg_connection* conn, void* ignored)
{
    std::string token = readpost(conn);
    if (token == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    auto it = m_cashe.get_by_token(token);
    if (!it)//invalid token
    {
        sendjson(conn, "{\"status\":-3}");
        return 1;

    }
    if (it->role != 0)//only admin can see user list
    {
        sendjson(conn, "{\"status\":-5}");
        return 1;
    }
    try
    {
        nanodbc::connection db(dsn);
        nanodbc::result res = execute(db, "SELECT * FROM users");
        json rows = json::array();
        while (res.next())
        {
            json row;

            row["id"] = res.get<int>("id");
            row["login"] = res.get<std::string>("login");
            row["name"] = res.get<std::string>("name");
            row["role"] = res.get<int>("role");
            // nullable fields
            if (!res.is_null("phone"))
                row["phone"] = res.get<std::string>("phone");
            else
                row["phone"] = nullptr;

            if (!res.is_null("email"))
                row["email"] = res.get<std::string>("email");
            else
                row["email"] = nullptr;
            row["is_active"] = res.get<int>("is_active");
            rows.push_back(row);
        }
        json response;
        response["status"] = 0;
        response["data"] = rows;
        std::string jstr = response.dump();
        sendjson(conn, jstr.c_str());
        return 1;
    }
    catch (...)
    {
    }
    sendjson(conn, "{\"status\":-7}");
    return 1;
}


/*
{
    token
    uid only if admin edit user
    name
    phone
    email
    password
    role
    is_active
}
*/
int user_edit(struct mg_connection* conn, void* ignored)
{
    std::string js = readpost(conn);
    if (js == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    try
    {
        json rs = json::parse(js);
        std::string token = rs["token"].get<std::string>();
        auto it = m_cashe.get_by_token(token);
        if (!it)
        {
            sendjson(conn, "{\"status\":-3}");
            return 1;
        }
        int target_id = -1;
        int is_admin = 0;
        if (it->role == 0)
            is_admin = 1;
        if (is_admin)
        {
            if (rs.contains("uid"))//admin edit user
                target_id = rs["uid"].get<int>();
            else//admin edit own data
                target_id = it->id;
        }
        else//user edit own data
        {
            target_id = it->id;
        }
        if (target_id == -1)
        {
            sendjson(conn, "{\"status\":-5}");
            return 1;

        }
        nanodbc::connection db(dsn);
        nanodbc::statement stmt(db);
        nanodbc::prepare(stmt, "{CALL user_edit(?,?,?,?,?,?,?,?)}");
        std::string name;
        std::string phone;
        std::string email;
        std::string password;
        int role = -1;
        int active = -1;
        stmt.bind(0, &target_id);
        // Name
        if (rs.contains("name") && !rs["name"].is_null())
        {
            name = rs["name"].get<std::string>();
            stmt.bind(1, name.c_str());
        }
        else
            stmt.bind_null(1);

        // Phone
        if (rs.contains("phone") && !rs["phone"].is_null())
        {
            phone = rs["phone"].get<std::string>();
            stmt.bind(2, phone.c_str());
        }
        else
            stmt.bind_null(2);
        // Email
        if (rs.contains("email") && !rs["email"].is_null())
        {
            email = rs["email"].get<std::string>();
            stmt.bind(3, email.c_str());
        }
        else
            stmt.bind_null(3);

        // Password
        if (rs.contains("password") && !rs["password"].is_null())
        {
            password = rs["password"].get<std::string>();
            stmt.bind(4, password.c_str());
        }
        else
            stmt.bind_null(4);

        // Role (admin only)
        if (is_admin && rs.contains("role") && !rs["role"].is_null())
        {
            role = rs["role"].get<int>();
            if ((role < 0) || (role > 2))
            {
                sendjson(conn, "{\"status\":-7}");
                return 1;
            }
            stmt.bind(5, &role);
        }
        else
            stmt.bind_null(5);
        // Active (admin only)
        if (is_admin && rs.contains("is_active") && !rs["is_active"].is_null())
        {
            active = rs["is_active"].get<int>();
            if ((active < 0) || (active > 1))
            {
                sendjson(conn, "{\"status\":-9}");
                return 1;
            }
            stmt.bind(6, &active);
        }
        else
            stmt.bind_null(6);

        // Admin flag
        stmt.bind(7, &is_admin);
        auto res = nanodbc::execute(stmt);
        if (res.next())
        {
            int status = res.get < int >("status");
            std::string answ = "{\"status\":" + std::to_string(status) + "}";
            sendjson(conn, answ.c_str());
            return 1;
        }
    }
    catch (...) {}
    sendjson(conn, "{\"status\":-11}");
    return 1;
}

//only token in post
const char * sessions_sql="SELECT \
s.id AS session_id,\
s.start_time,\
s.end_time,\
s.location_start_lat,\
s.location_start_lon,\
s.location_end_lat,\
s.location_end_lon,\
u.id AS user_id,\
u.name AS user_name,\
d.id AS device_id,\
d.ser_num AS device_serial_number,\
d.device_type,\
d.status AS device_status \
FROM sessions s \
LEFT JOIN users u ON s.user_id = u.id \
LEFT JOIN devices d ON s.device_id = d.id";

int sessions_list(struct mg_connection* conn, void* ignored)
{
    std::string token = readpost(conn);
    if (token == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    auto it = m_cashe.get_by_token(token);
    if (!it)//invalid token
    {
        sendjson(conn, "{\"status\":-3}");
        return 1;

    }
    if (it->role != 0)//only admin can see ыуыышщт list
    {
        sendjson(conn, "{\"status\":-5}");
        return 1;
    }
    try
    {
        nanodbc::connection db(dsn);
        nanodbc::result res = execute(db, sessions_sql);
        json rows = json::array();
        while (res.next())
        {
            json row;
            row["session_id"] = res.get<int>("session_id");
            row["stsrt_time"] = res.get<std::string>("start_time");
            
            if (!res.is_null("end_time"))
                row["end_time"] = res.get<std::string>("end_time");
            else
                row["end_time"] = nullptr;
            
            row["location_start_lat"] = res.get<float>("location_start_lon");
            row["location_start_lon"] = res.get<float>("location_start_lon");
            
            if (!res.is_null("location_end_lat"))
                row["location_end_lat"] = res.get<std::string>("location_end_lat");
            else
                row["location_end_lat"] = nullptr;

            if (!res.is_null("location_end_lon"))
                row["location_end_lon"] = res.get<std::string>("location_end_lon");
            else
                row["location_end_lon"] = nullptr;


            row["user_id"] = res.get<int>("user_id");
            row["user_name"] = res.get<std::string>("user_name");

            row["device_id"] = res.get<int>("device_id");
            row["device_serial_number"] = res.get<std::string>("device_serial_number");
            row["device_type"] = res.get<int>("device_type");
            row["device_status"] = res.get<int>("device_status");

            rows.push_back(row);
        }
        json response;
        response["status"] = 0;
        response["data"] = rows;
        std::string jstr = response.dump();
        sendjson(conn, jstr.c_str());
        return 1;
    }
    catch (...)
    {
    }
    sendjson(conn, "{\"status\":-7}");
    return 1;
}
/*
{
    "token":token,
    "uid":user_id,
    "serial":serial,
    "lon":longt,
    "lat":latt
}
*/
int session_create(struct mg_connection* conn, void* ignored)
{
    std::string  js = readpost(conn);
    if (js == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    try
    {
        json rs = json::parse(js);
        std::string token = rs["token"].get<std::string>();
        auto it = m_cashe.get_by_token(token);
        if (!it)//invalid token
        {
            sendjson(conn, "{\"status\":-3}");
            return 1;

        }
        if (it->role != 0)//only admin can creqate session
        {
            sendjson(conn, "{\"status\":-5}");
            return 1;
        }
        nanodbc::connection db(dsn);
        nanodbc::statement stmt(db);
        nanodbc::prepare(stmt, "CALL create_session(?,?,?,? )");
        
        uint32_t uid = rs["uid"].get<uint32_t>();
        std::string serial= rs["serial"].get<std::string>();
        float lat = rs["lat"].get<float>();
        float lon = rs["lon"].get<float>();
        stmt.bind(0, &uid);
        stmt.bind(1, serial.c_str());
        stmt.bind(2, &lat);
        stmt.bind(3, &lon);
        nanodbc::result res = execute(stmt);
        std::string answ;
        if (res.next())
        {
            int status = res.get<int>("status");
            if (status == 0)
            {
                uint64_t sid= res.get<uint64_t>("sid");
                answ = "{\"status\":0,\"sid\":" + std::to_string(sid) + "}";
            }
            else 
                answ = "{\"status\":"+ std::to_string(status) + "}";
            sendjson(conn, answ.c_str());
            return 1;

        }
    }
    catch (...) 
    {
    }
    sendjson(conn, "{\"status\":-7}");
    return 1;
}

/*
{
    "uid":user_id,
    "serial":serial,
}
*/
int session_start(struct mg_connection* conn, void* ignored)
{
    std::string js = readpost(conn);
    if (js == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    try
    {
        json rs = json::parse(js);
        uint32_t uid = rs["uid"].get<uint32_t>();
        std::string serial = rs["serial"].get<std::string>();
        nanodbc::connection db(dsn);
        nanodbc::statement stmt(db);
        nanodbc::prepare(stmt, "CALL start_session(?,?)");
        stmt.bind(0, serial.c_str());
        stmt.bind(1, &uid);
        nanodbc::result res = execute(stmt);
        std::string answ;
        if (res.next())
        {
            int status = res.get<int>("status");
            if (status == 0)
            {
                uint64_t sid = res.get<uint64_t>("sid");
                answ = "{\"status\":0,\"sid\":" + std::to_string(sid) + "}";
            }
            else
                answ = "{\"status\":" + std::to_string(status) + "}";
            sendjson(conn, answ.c_str());
            return 1;
        }
    }
    catch (...)
    {
    }
    sendjson(conn, "{\"status\":-7}");
    return 1;
}
/*
    device serial in post
*/
int session_token(struct mg_connection* conn, void* ignored)
{
    std::string serial = readpost(conn);
    if (serial == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    try
    {
        nanodbc::connection db(dsn);
        nanodbc::statement stmt(db);
        nanodbc::prepare(stmt, "select device_serial_to_id(?) as id");
        stmt.bind(0, serial.c_str());
        auto res = nanodbc::execute(stmt);
        uint32_t did = res.get<int>("id");
        if (did < 0)// no device found
        {
            sendjson(conn, "{\"status\":-3}");
            return 1;
        }
        nanodbc::prepare(stmt, "select * from sessions where device_id=? and end_time is null");
        stmt.bind(0, &did);
        res = nanodbc::execute(stmt);
        if (res.next())
        {
            std::string answ;
            uint64_t sid = res.get<uint64_t>("session_uid");
            answ = "{\"status\":0,\"sid\":" + std::to_string(sid) +"\"uid\":" + std::to_string(did) + "}";
            sendjson(conn, answ.c_str());
            return 1;
        }
        sendjson(conn, "{\"status\":-5}");
        return 1;
    }
    catch (...)
    {
    }
    sendjson(conn, "{\"status\":-7}");
    return 1;

}

//session token in post
int sessions_end(struct mg_connection* conn, void* ignored)
{
    std::string token = readpost(conn);
    if (token == "")
    {

        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    try
    {
        nanodbc::connection db(dsn);
        nanodbc::statement stmt(db);
        nanodbc::prepare(stmt, "update sessions set end_time=now() where session_uid=?");
        stmt.bind(0, token.c_str());
        nanodbc::result res = execute(stmt);
        if (res.affected_rows() > 0)
             sendjson(conn, "{\"status\":-0}");
        else
            sendjson(conn, "{\"status\":-3}");

    }
    catch (...)
    {
    }
    sendjson(conn, "{\"status\":-7}");
    return 1;
}

//admin token in post
int device_list(struct mg_connection* conn, void* ignored)
{
    std::string token = readpost(conn);
    if (token == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    auto it = m_cashe.get_by_token(token);
    if (!it)//invalid token
    {
        sendjson(conn, "{\"status\":-3}");
        return 1;
    }
    if (it->role != 0)//only admin can see ыуыышщт list
    {
        sendjson(conn, "{\"status\":-5}");
        return 1;
    }
    try
    {
        nanodbc::connection db(dsn);
        nanodbc::result res = execute(db, "select * from devices");
        json rows = json::array();
        while (res.next())
        {
            json row;
            row["id"] = res.get<int>("id");
            row["ser_num"] = res.get<std::string>("ser_num");
            row["device_type"] = res.get<std::string>("device_type");
            if (!res.is_null("battery_capacity"))
                row["battery_capacity"] = res.get<int>("battery_capacity");
            else
                row["battery_capacity"] = nullptr;

            if (!res.is_null("calibration_date"))
                row["calibration_date"] = res.get<std::string>("calibration_date");
            else
                row["calibration_date"] = nullptr;

            if (!res.is_null("last_maintenance"))
                row["last_maintenance"] = res.get<std::string>("last_maintenance");
            else
                row["last_maintenance"] = nullptr;

            if (!res.is_null("status"))
                row["status"] = res.get<int>("status");
            else
                row["status"] = nullptr;

            if (!res.is_null("created_at"))
                row["created_at"] = res.get<int>("created_at");
            else
                row["created_at"] = nullptr;
            rows.push_back(row);
        }
        json response;
        response["status"] = 0;
        response["data"] = rows;
        std::string jstr = response.dump();
        sendjson(conn, jstr.c_str());
        return 1;
    }
    catch (...) {}
    sendjson(conn, "{\"status\":-7}");
    return 1;
}


/*
{
    "token":"admin _token",
    "id":"device_id",
    "battary":battary,
    "date_calib":date,
    "last_mtn":lmn,
    "status":status
}
*/
int device_edit(struct mg_connection* conn, void* ignored)
{
    std::string js = readpost(conn);
    if (js == "")
    {
        sendjson(conn, "{\"status\":-1}");
        return 1;
    }
    try
    {
        json rs = json::parse(js);
        std::string token = rs["token"].get<std::string>();
        auto it = m_cashe.get_by_token(token);
        if (!it)
        {
            sendjson(conn, "{\"status\":-3}");
            return 1;
        }
        if (it->role != 0)//only admin token
        {
            sendjson(conn, "{\"status\":-5}");
            return 1;
        }
        int id = rs["id"].get<int>();
        bool has_battery = rs.contains("battery") && !rs["battery"].is_null();
        int p_battery = has_battery ? rs["battery"].get<int>() : 0;

        bool has_status = rs.contains("status") && !rs["status"].is_null();
        int p_status = has_status ? rs["status"].get<int>() : 0;

        std::string p_date_calib = (rs.contains("date_calib") && !rs["date_calib"].is_null())
            ? rs["date_calib"].get<std::string>() : "";

        std::string p_last_mtn = (rs.contains("last_mtn") && !rs["last_mtn"].is_null())
            ? rs["last_mtn"].get<std::string>() : "";
        nanodbc::connection db(dsn);
        nanodbc::statement stmt(db);
        nanodbc::prepare(stmt, NANODBC_TEXT("{call device_edit(?, ?, ?, ?, ?)}"));

        stmt.bind(0, &id);
        if (has_battery) stmt.bind(1, &p_battery); else stmt.bind_null(1);
        if (!p_date_calib.empty()) stmt.bind(2, p_date_calib.c_str()); else stmt.bind_null(2);
        if (!p_last_mtn.empty()) stmt.bind(3, p_last_mtn.c_str()); else stmt.bind_null(3);
        if (has_status) stmt.bind(4, &p_status); else stmt.bind_null(4);
        auto res = nanodbc::execute(stmt);
        if (res.next())
        {
            int status = res.get<int>("status");
            std::string answ = "{\"status\":" + std::to_string(status) + "}";
            sendjson(conn, answ.c_str());
            return 1;
        }
        sendjson(conn, "{\"status\":-5}");
        return 1;
    }
    catch (...)
    {
    }
    sendjson(conn, "{\"status\":-7}");
    return 1;

}

/*
{
    "token":"admin_token",
    "serial":"device_serial",
    "type":"device_type",
    "status":"status"
}
*/
int device_create(struct mg_connection* conn, void* ignored)
{
        return 1;
        std::string js = readpost(conn);
        if (js == "")
        {
            sendjson(conn, "{\"status\":-1}");
            return 1;
        }
        try
        {
            json rs = json::parse(js);
            std::string token = rs["token"].get<std::string>();
            auto it = m_cashe.get_by_token(token);
            if (!it)
            {
                sendjson(conn, "{\"status\":-3}");
                return 1;
            }
            if (it->role != 0)
            {
                sendjson(conn, "{\"status\":-5}");
                return 1;
            }
            std::string serial = rs["serial"].get<std::string>();
            int type = rs["type"].get<int>();
            int status = rs["status"].get<int>();
            nanodbc::connection db(dsn);
            nanodbc::statement stmt(db);
            nanodbc::prepare(stmt, "call device_create(?,?,?)");
            stmt.bind(0, serial.c_str());
            stmt.bind(1, &type);
            stmt.bind(2, &status);
            auto res = nanodbc::execute(stmt);
            if (res.next())
            {
                status = res.get<int>("status");
                std::string answ = "{\"status\":" + std::to_string(status) + "}";
                sendjson(conn, answ.c_str());
                return 1;
            }
            sendjson(conn, "{\"status\":-9}");
            return 1;
        }
        catch (...)
        {
        }
        sendjson(conn, "{\"status\":-7}");
        return 1;

}

/*
{
    "sid":id,    
    "lon":lon,
    "lat":lat,
    "battary":bat,
    "rad_type":rtype,
    "der":der,
    "dose":dose,
    "acc_time":at,
    "state":state,
    "alarm_t":alsrm,
    "units":units
}   
*/
int device_measure(struct mg_connection* conn, void* ignored)
{
    
    return 1;
}

tsentry epoint[] = {
    {"/api/user/login",user_login},
    {"/api/user/create",user_create},
    {"/api/user/logout",user_logout},
    {"/api/user/list",user_list},
    {"/api/user/edit",user_edit},
    {"/api/user/id_token",user_id_token},

    {"/api/device/list",device_list},
    {"/api/device/edit",device_edit},
    {"/api/device/create",device_create},
    {"/api/device/sesion_token",session_token},
    {"/api/device/measure",device_measure},


    {"/api/session/start",session_start},
    {"/api/session/create",session_create},
    {"/api/session/list",sessions_list},
    {"/api/session/end",sessions_end},
//    {"/api/session/token",session_token},
};
int epoint_count = sizeof(epoint) / sizeof(tsentry);
