#pragma once
#include "limits.hpp"
#include "view.hpp"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "vendor/stb_image_write.h"

namespace dq {
// Зберігаємо тільки клієнтську область застосунку, без робочого столу.
inline void pngWrite(void* context,void* bytes,int count) {
    static_cast<std::ofstream*>(context)->write(static_cast<char*>(bytes),count);
}
inline void saveFrame(HWND h,View& v,const fs::path& to) {
    InvalidateRect(h,nullptr,FALSE); UpdateWindow(h);
    v.paint();
    vector<unsigned char> rgb;
    rgb.reserve(v.width*v.height*3);
    for(auto c:v.pixels){
        rgb.push_back((c>>16)&255);rgb.push_back((c>>8)&255);rgb.push_back(c&255);
    }
    std::ofstream f(to,std::ios::binary);
    int ok=stbi_write_png_to_func(pngWrite,&f,v.width,v.height,3,rgb.data(),v.width*3);
    f.close();
    if(!ok||!f)throw std::runtime_error("PNG");
}
inline void demonstrate(HWND h,View& v){
    if(MessageBoxW(h,L"Створити нову папку Proof поруч із програмою (близько 34 МіБ), "
        L"перевірити локальну квоту та зберегти три зображення й CSV?\n"
        L"Зображення і CSV міститимуть шлях до тестового каталогу. Системні квоти не змінюються.",
        L"Демонстрація QuotaScope",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
    fs::path testPath,dir;
    bool changed=false;
    try{
        wchar_t exe[32768]={};
        DWORD len=GetModuleFileNameW(nullptr,exe,32768);
        if(!len||len==32768)throw std::runtime_error("path");
        dir=fs::path(exe).parent_path()/(L"Proof-"+std::to_wstring(GetTickCount64()));
        if(!fs::create_directory(dir))throw std::runtime_error("output");
        auto root=dir/L"Demo";
        testPath=root/L"Відео";
        auto make=[](fs::path p,int mib) {
            fs::create_directories(p.parent_path());
            std::ofstream out(p,std::ios::binary);
            out.seekp(std::streamoff(mib*MiB-1));out.put(0);out.close();
            if(!out)throw std::runtime_error("file");
        };
        make(testPath/L"Clip.bin",12);
        make(testPath/L"Archive"/L"Part.bin",6);
        make(root/L"Фото"/L"A.bin",7); make(root/L"Фото"/L"B.bin",2);
        make(root/L"Документи"/L"Text.bin",3);make(root/L"Index.bin",1);
        fs::create_directories(root/L"Порожня"); make(dir/L"Extra.bin",2);
        std::atomic_bool cancel{false};
        Report report=scan(root,cancel);
        if(report.total.bytes!=31*MiB||report.total.files!=6||report.total.errors||
           report.total.links||report.rows.size()!=4||report.rows[0].path!=testPath||
           report.rows[0].bytes!=18*MiB||readLimit(testPath)!=0)
            throw std::runtime_error("scan");
        v.data=std::move(report);v.selected=0;v.first=0;v.hover=0;
        v.notice="Аналіз завершено.";
        saveFrame(h,v,dir/L"01.png");
        auto apply=[&](Bytes q){
            if(!setLimit(testPath,q))throw std::runtime_error("write");
            changed=true;
            v.current().limit=readLimit(testPath);
            if(v.current().limit!=q)throw std::runtime_error("read");
        };
        apply(20*MiB);
        v.notice="Локальну квоту збережено.";
        saveFrame(h,v,dir/L"02.png");
        if(!saveCsv(v.data,dir/L"Report.csv"))throw std::runtime_error("csv");
        apply(16*MiB);
        v.notice=copyChecked(dir/L"Extra.bin",testPath,readLimit,cancel);
        if(v.notice.find("Недостатньо")!=0||fs::exists(testPath/L"Extra.bin"))
            throw std::runtime_error("copy");
        saveFrame(h,v,dir/L"03.png");
        if(!setLimit(testPath,0))throw std::runtime_error("clear");
        changed=false;v.current().limit=0;
        if(readLimit(testPath)!=0)throw std::runtime_error("verify");
        v.notice="Демонстрацію завершено. Тестову квоту знято.";
        info(h,L"Перевірено облік, локальну квоту й відмову в копіюванні.\n"
            L"Файли 01.png, 02.png, 03.png та Report.csv збережено в\n"+dir.wstring());
    } catch(...){
        if(changed && setLimit(testPath,0))v.current().limit=0;
        v.notice="Демонстрацію перервано.";
        info(h,L"Не вдалося завершити демонстрацію. Перевірте вільне місце та права "
            L"запису поруч із програмою. Спробуйте звичайну локальну папку без синхронізації.\n"+dir.wstring());
    }
    InvalidateRect(h,nullptr,FALSE);
}
}
