#pragma once
#include "http.h"
#include <cmath>

namespace upload_fields {
inline void valid(bool ok, const char* field, const char* why)
{
    if (!ok) throw ApiError(API_BAD_REQUEST, why, field);
}

inline long long integer(const json& obj, const char* key, long long top)
{
    auto n = req_int(obj,key);
    valid(n>=0 && n<=top,key,"integer out of range");
    return n;
}

inline std::string calendarTime(std::string t, const char* field)
{
    const char* shape="0000-00-00T00:00:00";
    valid(t.size()==19,field,"expected YYYY-MM-DDThh:mm:ss");
    for (size_t j=0;j<t.size();++j)
        valid(shape[j]=='0' ? t[j]>='0' && t[j]<='9' : t[j]==shape[j],field,"invalid date format");
    auto num=[&](int i){return std::stoi(t.substr(i,2));};
    int y=std::stoi(t.substr(0,4)), m=num(5), day=num(8);
    int months[]={0,31,28,31,30,31,30,31,31,30,31,30,31};
    if (y%4==0 && (y%100!=0 || y%400==0)) ++months[2];
    valid(y>=1001 && y<=9998 && m>=1 && m<=12 && day>=1 && day<=months[m] &&
          num(11)<24 && num(14)<60 && num(17)<60,field,"invalid calendar date or time");
    return t;
}

inline float reading(const json& e,const char* key)
{
    valid(e.contains(key) && e[key].is_number(),key,"expected number");
    double n=e[key].get<double>();
    valid(std::isfinite(n) && n>=0 && n<=3.4028234663852886e38,key,"out of float32 range");
    return n==0 ? 0.0f : static_cast<float>(n);
}

} // namespace upload_fields
