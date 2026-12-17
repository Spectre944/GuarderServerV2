#include "handlers.h"
#include "db.h"
#include "auth.h"
#include "config.h"
#include "crypto.h"
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <algorithm>

json h_session_attach(Request& req)
{
    auto serial = req_str(req.body, "serial", 50);
    auto lease = g_db.acquire();
    auto& c = lease.conn();
    auto p = authenticate(c, req.body);
    require(p, "session.attach");
    if (p.client != "android") throw ApiError(API_FORBIDDEN, "android required");
    auto r = Query(c, "SELECT d.status,s.id AS sid,s.user_id,CAST(s.session_uid AS CHAR) AS secret,"
        + sql_iso("s.start_time") + " AS opened FROM devices d LEFT JOIN sessions s "
        "ON s.live_device_key=d.id WHERE d.ser_num=?").s(serial).run();
    if (!r.next()) throw ApiError(API_DEVICE_NOT_FOUND, "device not found", "serial");
    if (r.get<int>("status")) throw ApiError(API_MAINTENANCE, "device unavailable", "serial");
    if (col_int(r,"user_id") != p.user_id) throw ApiError(API_NOT_ISSUED, "not issued to you");
    return {{"status",0},{"session_id",r.get<int>("sid")},{"session_token",r.get<std::string>("secret")},
            {"opened_at",r.get<std::string>("opened")}};
}

namespace {
bool digits(const std::string& value)
{
    return !value.empty() && std::all_of(value.begin(), value.end(), [](char c){return c>='0' && c<='9';});
}

void valid(bool ok, const char* field, const char* why)
{
    if (!ok) throw ApiError(API_BAD_REQUEST, why, field);
}

long long integer(const json& obj, const char* key, long long top)
{
    auto n = req_int(obj,key);
    valid(n>=0 && n<=top,key,"integer out of range");
    return n;
}

std::string localTime(const json& e)
{
    auto t=req_str(e,"device_time",19);
    const char* shape="0000-00-00T00:00:00";
    valid(t.size()==19,"device_time","expected YYYY-MM-DDThh:mm:ss");
    for (size_t j=0;j<t.size();++j)
        valid(shape[j]=='0' ? t[j]>='0' && t[j]<='9' : t[j]==shape[j],"device_time","invalid local time");
    auto num=[&](int i){return std::stoi(t.substr(i,2));};
    int y=std::stoi(t.substr(0,4)), m=num(5), day=num(8);
    int months[]={0,31,28,31,30,31,30,31,31,30,31,30,31};
    if (y%4==0 && (y%100!=0 || y%400==0)) ++months[2];
    valid(y>=1001 && y<=9998 && m>=1 && m<=12 && day>=1 && day<=months[m] &&
          num(11)<24 && num(14)<60 && num(17)<60,"device_time","invalid calendar date or time");
    return t;
}

struct Coordinate {
    std::string raw;
    std::optional<double> degrees;
};

Coordinate coordinate(const json& e, bool lat)
{
    const char* key=lat ? "lat_raw" : "lon_raw";
    auto raw=req_str(e,key,12);
    if (raw.find_first_not_of("0 ")==std::string::npos) return {"0",std::nullopt};
    size_t width=lat ? 2 : 3;
    std::string value=raw;
    if (value.size()==width+9 && value[width]==' ' && value[width+3]=='.') value.erase(width,1);
    if (value.size()==width+8 && value[width+2]=='.') value.erase(width+2,1);
    valid(value.size()==width+7 && digits(value.substr(0,width+6)),key,"expected degrees and minutes");
    char end=value.back();
    valid(lat ? (end=='N'||end=='S') : (end=='E'||end=='W'),key,"invalid hemisphere");
    int deg=std::stoi(value.substr(0,width)), minutes=std::stoi(value.substr(width,6));
    double x=deg+minutes/600000.0;
    valid(minutes<600000 && x<=(lat?90:180),key,"coordinate out of range");
    return {value,(end=='S'||end=='W') ? -x : x};
}

float reading(const json& e,const char* key)
{
    valid(e.contains(key) && e[key].is_number(),key,"expected number");
    double n=e[key].get<double>();
    valid(std::isfinite(n) && n>=0 && n<=3.4028234663852886e38,key,"out of float32 range");
    return n==0 ? 0.0f : static_cast<float>(n);
}

uint32_t bits(float value)
{
    uint32_t u;
    std::memcpy(&u,&value,sizeof(u));
    return u;
}

void validateRaw(const std::string& raw)
{
    const std::string alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const auto last=raw.find_last_not_of('=');
    valid(!raw.empty() && raw.size()%4==0 && last!=std::string::npos &&
          raw.size()-last<=3 && raw.find_first_not_of(alphabet)>last,"raw","invalid base64");
    auto pad=raw.size()-last-1;
    auto len=raw.size()/4*3-pad;
    valid((len==44 || len==56 || len==66) && (alphabet.find(raw[last]) & ((1u<<(2*pad))-1))==0,
          "raw","expected canonical base64 of 44, 56 or 66 bytes");
}

struct Target { long long id, device; };

Target authorize(nanodbc::connection& c,const Principal& p,const json& b)
{
    auto id=integer(b,"session_id",2147483647);
    auto rescue=opt_int(b,"rescue_session_id");
    auto row=Query(c,"SELECT device_id,user_id,status,CAST(session_uid AS CHAR) AS secret,"
        "(end_time>=TIMESTAMPADD(HOUR, -?, UTC_TIMESTAMP())) AS recent "
        "FROM sessions WHERE id=? FOR UPDATE").i(g_cfg.upload_window_h).i(id).run();
    if (!row.next()) throw ApiError(API_SESSION_CLOSED,"unknown session");
    int did=row.get<int>("device_id");
    if (p.role==0) {
        valid(!rescue,"rescue_session_id","admin must address the target session directly");
        return {id,did};
    }
    if (p.user_id!=row.get<int>("user_id") ||
        opt_str(b,"session_token",20).value_or("")!=row.get<std::string>("secret"))
        throw ApiError(API_SESSION_FOREIGN,"session token mismatch");
    bool active=row.get<std::string>("status")=="active";
    if (rescue) {
        auto prev=Query(c,"SELECT id,flash_cleared_at IS NULL AS pending FROM sessions "
            "WHERE device_id=? AND id<? ORDER BY id DESC LIMIT 1 FOR UPDATE").i(did).i(id).run();
        if (!active || !prev.next() || prev.get<int>("id")!=*rescue || !prev.get<int>("pending"))
            throw ApiError(API_SESSION_FOREIGN,"invalid rescue session");
        return {*rescue,did};
    }
    if (!active && !row.get<int>("recent",0)) throw ApiError(API_SESSION_CLOSED,"upload window closed");
    return {id,did};
}

// Normalize to wire precision before hashing. Transport and BLE indices are excluded.
bool storeEvent(nanodbc::connection& c, Target target,const json& e,const std::string& pkg,
                const std::string& source,int offset)
{
    valid(e.is_object(),"events","expected event object");
    auto type=integer(e,"event_type",9);
    auto time=localTime(e);
    auto lat=coordinate(e,true),lon=coordinate(e,false);
    valid(bool(lat.degrees)==bool(lon.degrees),"lon_raw","incomplete GPS pair");
    auto der=reading(e,"der"),dose=reading(e,"dose");
    auto acc=integer(e,"acc_time",4294967295LL);
    auto num=opt_int(e,"event_num");
    valid(!num || (*num>=0 && *num<=65535 && source=="bt"),"event_num","expected BLE uint16 or null");
    auto raw=opt_str(e,"raw",88);
    if (raw) validateRaw(*raw);
    auto key=json::array({target.device,type,time,lat.raw,lon.raw,bits(der),bits(dose),acc}).dump();
    try {
        Query(c,"INSERT INTO device_events(session_id,device_id,event_type,device_time_raw,"
              "`timestamp`,lat_raw,lon_raw,lat,lon,DER,dose,acc_time,event_num,event_hash,raw,package_id,source,received_at) "
              "VALUES(?,?,?,?,TIMESTAMPADD(MINUTE,?,CAST(? AS DATETIME)),?,?,?,?,?,?,?,?,"
              "UNHEX(SHA2(?,256)),FROM_BASE64(?),?,?,UTC_TIMESTAMP())")
            .i(target.id).i(target.device).i(type).s(time).i(-offset).s(time)
            .s(lat.raw).s(lon.raw).d(lat.degrees).d(lon.degrees).d(der).d(dose).i(acc).i(num)
            .s(key).s(raw).s(pkg).s(source).exec();
        return true;
    } catch (const nanodbc::database_error& ex) {
        if (ex.state()!="23000") throw;
        auto hit=Query(c,"SELECT session_id FROM device_events WHERE device_id=? AND event_hash=UNHEX(SHA2(?,256)) FOR UPDATE")
            .i(target.device).s(key).run();
        if (!hit.next()) throw;
        valid(hit.get<int>("session_id")==target.id,"session_id","event already assigned to another session");
        return false;
    }
}
} // namespace

json h_events_upload(Request& req)
{
    const auto& b=req.body;
    auto lease=g_db.acquire();
    auto& c=lease.conn();
    auto p=authenticate(c,b);
    require(p,"data.upload");
    auto source=req_str(b,"source",3);
    valid(source=="bt" || source=="usb","source","expected bt or usb");
    if (!(p.role==0 ? p.client=="admin" && source=="usb" : p.client=="android" && source=="bt"))
        throw ApiError(API_FORBIDDEN,"source does not match client");
    auto pkg=req_str(b,"package_id",36);
    valid(pkg.size()==36,"package_id","expected UUID");
    for (size_t i=0;i<pkg.size();++i) {
        bool sep=i==8 || i==13 || i==18 || i==23;
        valid(sep ? pkg[i]=='-' : std::isxdigit(static_cast<unsigned char>(pkg[i]))!=0,"package_id","invalid UUID");
    }
    valid(b.contains("events") && b["events"].is_array() && !b["events"].empty(),"events","expected nonempty array");
    const auto& events=b["events"];
    if (events.size()>500) throw ApiError(API_TOO_LARGE,"maximum 500 events","events");
    auto notes=b.value("client_notes",json::array());
    valid(notes.is_array(),"client_notes","expected array");
    for (const auto& note : notes) valid(note.is_string(),"client_notes","expected strings");
    const int offset=g_cfg.device_utc_offset_minutes;
    if (offset==9999) throw ApiError(API_INTERNAL,"configure device_utc_offset_minutes before upload");
    nanodbc::transaction tx(c);
    Target target=authorize(c,p,b);
    auto digest=crypto::blake2b256_hex(json::array({target.id,p.user_id,source,events,notes}).dump());
    // The first receipt is immutable, including its original counters.
    Query(c,"INSERT INTO upload_packages(package_id,session_id,user_id,source,received_at,event_count,"
        "uploaded_count,duplicate_count,rejected_count,client_notes,payload_hash) "
        "VALUES(?,?,?,?,UTC_TIMESTAMP(),?,0,0,0,?,UNHEX(?)) ON DUPLICATE KEY UPDATE package_id=package_id")
        .s(pkg).i(target.id).i(p.user_id).s(source).i(events.size()).s(notes.dump()).s(digest).exec();
    auto receipt=Query(c,"SELECT (payload_hash=UNHEX(?)) AS matches, "
        "(uploaded_count+duplicate_count+rejected_count=0) AS fresh FROM upload_packages WHERE package_id=? FOR UPDATE")
        .s(digest).s(pkg).run();
    if (!receipt.next() || !receipt.get<int>("matches",0))
        throw ApiError(API_BAD_REQUEST,"package_id reused for different payload","package_id");
    int uploaded=0,duplicates=0;
    json rejected=json::array();
    for (size_t i=0;i<events.size();++i) {
        try {
            if (storeEvent(c,target,events[i],pkg,source,offset)) ++uploaded;
            else ++duplicates;
        } catch (const ApiError& e) {
            rejected.push_back({{"index",i},{"field",e.field},{"reason",e.what()}});
        }
    }
    if (receipt.get<int>("fresh"))
        Query(c,"UPDATE upload_packages SET uploaded_count=?,duplicate_count=?,rejected_count=? WHERE package_id=?")
            .i(uploaded).i(duplicates).i(rejected.size()).s(pkg).exec();
    tx.commit();
    return {{"status",0},{"uploaded_count",uploaded},{"duplicate_count",duplicates},{"rejected",rejected}};
}
