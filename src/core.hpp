#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <vector>
#include <string>
#include <limits>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace dq {
namespace fs = std::filesystem;
using std::string;
using std::vector;
using std::to_string;
using Bytes = std::uint64_t;
constexpr Bytes MiB = 1048576;
struct Row {
    fs::path path;
    Bytes bytes=0, files=0, errors=0, links=0, limit=0;
};
struct Report {
    Row total;
    vector<Row> rows;
    bool cancelled=false;
};
inline string name(const fs::path& p) {
    return (p.filename().empty()?p:p.filename()).u8string();
}
inline string sizeText(Bytes b) {
    if(b<1024) return to_string(b)+" Б";
    const char* units[]={"КіБ","МіБ","ГіБ","ТіБ","ПіБ","ЕіБ"};
    double v=b/1024.; int i=0;
    while(v>=1024 && i<5){v/=1024;++i;}
    std::ostringstream s;
    s<<std::fixed<<std::setprecision(v==std::uint64_t(v)?0:2)<<v<<" "<<units[i];
    auto t=s.str(); std::replace(t.begin(),t.end(),'.',','); return t;
}
inline Bytes parseMiB(const string& s) {
    if(s.empty() || s.size()>9 || s.find_first_not_of("0123456789")!=string::npos) return 0;
    return std::stoull(s)*MiB;
}
inline string state(const Row& r) {
    if(r.errors) return "Неповні дані";
    if(!r.limit) return "Без квоти";
    if(r.bytes>r.limit) return "Перевищено";
    if(r.bytes==r.limit) return "Вичерпано";
    if(r.bytes>=r.limit-r.limit/10) return "Увага";
    return "У нормі";
}
inline bool fits(const Row& r, Bytes extra) {
    if(r.errors || r.links) return false;
    if(!r.limit) return true;
    return r.bytes<=r.limit && extra<=r.limit-r.bytes;
}
inline bool isLink(const fs::path& p, std::error_code& ec) {
#ifdef _WIN32
    DWORD a=GetFileAttributesW(p.c_str());
    if(a==INVALID_FILE_ATTRIBUTES) {
        ec=std::error_code(GetLastError(),std::system_category());
        return false;
    }
    ec.clear();
    return (a & FILE_ATTRIBUTE_REPARSE_POINT)!=0;
#else
    return fs::is_symlink(fs::symlink_status(p,ec));
#endif
}
// Підрахунок за шляхами. Для кожного підкаталогу першого рівня
// накопичується окремий підсумок, для кореневих файлів — лише загальний.
inline Report scan(const fs::path& root, const std::atomic_bool& stop) {
    Report out; out.total.path=root;
    struct Job {fs::path dir; size_t index;};
    constexpr size_t top=size_t(-1);
    vector<Job> jobs{{root,top}};
    while(!jobs.empty() && !stop) {
        auto job=jobs.back(); jobs.pop_back();
        auto bucket=[&]() -> Row& {
            return job.index==top ? out.total : out.rows[job.index];
        };
        std::error_code ec;
        if(isLink(job.dir,ec)){ ++bucket().links; continue; }
        if(ec){ ++bucket().errors; continue; }
        fs::directory_iterator it(job.dir,ec),end;
        if(ec){ ++bucket().errors; continue; }
        for(;it!=end && !stop;it.increment(ec)) {
            if(ec) break;
            auto p=it->path();
            std::error_code err;
            if(isLink(p,err)){ ++bucket().links; continue; }
            if(err){ ++bucket().errors; continue; }
            auto st=it->symlink_status(err);
            if(err){ ++bucket().errors; continue; }
            if(fs::is_directory(st)) {
                size_t k=job.index;
                if(k==top){ k=out.rows.size(); out.rows.push_back(Row{p}); }
                jobs.push_back({p,k});
            } else if(fs::is_regular_file(st)) {
                auto n=it->file_size(err);
                Row& r=bucket();
                if(err || n>std::numeric_limits<Bytes>::max()-r.bytes) ++r.errors;
                else { r.bytes+=n; ++r.files; }
            } else ++bucket().links;
        }
        if(ec) ++bucket().errors;
    }
    if(stop){ out.cancelled=true; return out; }
    for(const auto& r:out.rows) {
        if(r.bytes>std::numeric_limits<Bytes>::max()-out.total.bytes) ++out.total.errors;
        else out.total.bytes+=r.bytes;
        out.total.files+=r.files;
        out.total.errors+=r.errors;
        out.total.links+=r.links;
    }
    std::sort(out.rows.begin(),out.rows.end(),[](const Row& a,const Row& b){
        if(a.bytes!=b.bytes) return a.bytes>b.bytes;
        return a.path<b.path;
    });
    return out;
}
inline string csvField(string s) {
    if(!s.empty() && string("=+-@\t\r\n").find(s[0])!=string::npos) s.insert(0,"'");
    string result="\"";
    for(char c:s){if(c=='"') result+='"'; result+=c;}
    return result+'"';
}
inline bool saveCsv(const Report& data,const fs::path& path) {
    std::ofstream out(path,std::ios::binary);
    out<<"\xEF\xBB\xBFТип;Шлях;Байти;Файли;Квота (Б);Стан;Помилки;Пропущено\r\n";
    auto line=[&](const Row& r,const char* type){
        out<<type<<';'<<csvField(r.path.u8string())<<';'<<r.bytes<<';'<<r.files<<';'
           <<(r.limit?to_string(r.limit):"")<<';'<<state(r)<<';'<<r.errors<<';'<<r.links<<"\r\n";
    };
    line(data.total,"Разом");
    for(auto& r:data.rows) line(r,"Папка");
    out.close(); return bool(out);
}
// Перевіряємо свіжі розміри цільової папки та всіх її батьків з квотою.
template<class ReadLimit>
string copyChecked(const fs::path& src,const fs::path& dest,ReadLimit read,const std::atomic_bool& stop) {
    std::error_code ec;
    if(isLink(src,ec)||ec||!fs::is_regular_file(src,ec)||ec) return "Файл недоступний або є посиланням.";
    auto n=fs::file_size(src,ec);
    if(ec) return "Не вдалося визначити розмір файлу.";
    for(auto p=dest;!p.empty();p=p.parent_path()) {
        if(isLink(p,ec)||ec) return "Недоступний шлях або точка повторного аналізу.";
        auto q=read(p);
        if(q) {
            auto check=scan(p,stop);
            if(stop) return "Скасовано.";
            check.total.limit=q;
            if(check.total.links||check.total.errors) return "Облік неповний. Копіювання зупинено.";
            if(!fits(check.total,n)) return "Недостатньо квоти у папці «"+name(p)+"».";
        }
        if(p==p.parent_path()) break;
    }
    if(stop) return "Скасовано.";
    if(!fs::copy_file(src,dest/src.filename(),fs::copy_options::none,ec))
        return "Копіювання не виконано. Перевірте права, назву та місце на диску.";
    return "Файл скопійовано.";
}
}
