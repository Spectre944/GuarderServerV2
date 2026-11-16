// gusard.cpp : Этот файл содержит функцию "main". Здесь начинается и заканчивается выполнение программы.
//

#include "gusard.h"

std::string path;
std::string ssl_path;
std::string webroot;
std::string ports;
std::string dsn;

SessionCache m_cashe;

bool readcoonfig()
{
    std::ifstream fs(path + "config.json");
    if (!fs.is_open())
    {
        std::cout << "error load  config file " << path + "config.json";
        return false;
    }
    try
    {
        json rs = json::parse(fs);
        dsn = rs["dsn"].get<std::string>();
        webroot = rs["web_root"].get<std::string>();
        ssl_path = rs["ssl_path"].get<std::string>();
        ports = rs["ports"].get<std::string>();
        return true;
    }
    catch (...) {}
    return false;
}

bool testdatabase()
{
    try
    {
        nanodbc::connection db(dsn);
        return db.connected();
    }

    catch (...)
    {
    }
    return false;
}

int main()
{
    path = fs::current_path().string() + "\\";
    std::cout <<"work dir : "<< path << "\n";
    if (!readcoonfig())
        return 0;

    if (!testdatabase())
    {
        std::cout << "Error connect to database\n";
        return 0;
    }
    const char* options[] =
    {
        "listening_ports", ports.c_str(),//"8080,8443s  ",  // 's' → enable SSL
        "ssl_certificate", ssl_path.c_str(),//"c:\\Users\\tema\\work\\server.pem",
        "error_log_file", "c:\\Users\\tema\\work\\error.log",
        "document_root", webroot.c_str(),//"c:\\Users\\tema\\source\\repos\\xcams\\web",
        "num_threads", "16",
        NULL
    };
    struct mg_context* ctx;
    struct mg_callbacks callbacks;
    memset(&callbacks, 0, sizeof(callbacks));
    ctx = mg_start(&callbacks, NULL, options);
    for (int i = 0; i < epoint_count; i++)
        mg_set_request_handler(ctx, epoint[i].path, epoint[i].ptr, NULL);

    std::cout << "service start ok\n";
    std::string l;
    std::cin >> l;
}


