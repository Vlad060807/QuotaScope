#pragma once
#include "core.hpp"
#include <initguid.h>
#include <dskquota.h>
#include <stdexcept>
namespace dq {
using std::wstring;
constexpr auto key=L"Software\\QuotaScope\\Folders";
inline Bytes readLimit(const fs::path& path) {
    Bytes q=0; DWORD n=sizeof(q);
    auto err=RegGetValueW(HKEY_CURRENT_USER,key,path.c_str(),RRF_RT_REG_QWORD,nullptr,&q,&n);
    if(err==ERROR_FILE_NOT_FOUND || err==ERROR_PATH_NOT_FOUND)return 0;
    if(err!=ERROR_SUCCESS)throw std::runtime_error("Registry read");
    return q;
}
inline bool setLimit(const fs::path& path,Bytes q) {
    if(!q)return RegDeleteKeyValueW(HKEY_CURRENT_USER,key,path.c_str())==ERROR_SUCCESS;
    return RegSetKeyValueW(HKEY_CURRENT_USER,key,path.c_str(),REG_QWORD,&q,sizeof(q))==ERROR_SUCCESS;
}
template<class T> struct Com {
    T* p=nullptr;
    T* operator->()const{return p;}
    ~Com(){if(p)p->Release();}
    Com()=default; Com(const Com&)=delete;
};
inline void info(HWND h,const wstring& s){
    MessageBoxW(h,s.c_str(),L"QuotaScope",MB_OK|MB_ICONINFORMATION);
}
inline wstring amount(LONGLONG bytes) {
    return bytes<0?L"без обмеження":std::to_wstring(bytes)+L" Б";
}
// Це окремий механізм Windows. Програма не змінює режим цілого тому.
inline void ntfs(HWND h,const wstring& volume,const wstring& account,Bytes requested) {
    auto ok=[](HRESULT hr){if(FAILED(hr)) throw hr;};
    try{
        Com<IDiskQuotaControl> q;
        ok(CoCreateInstance(CLSID_DiskQuotaControl,nullptr,CLSCTX_INPROC_SERVER,
                            IID_IDiskQuotaControl,reinterpret_cast<void**>(&q.p)));
        ok(q->Initialize(volume.c_str(),requested!=0));
        DWORD flags=0; ok(q->GetQuotaState(&flags));
        if(DISKQUOTA_IS_DISABLED(flags))return info(h,L"На томі вимкнено квоти. Режим не змінено.");
        if(flags&DISKQUOTA_FILESTATE_MASK)return info(h,L"Облік ще не завершено. Повторіть пізніше.");
        Com<IDiskQuotaUser> user;
        ok(q->FindUserName(account.c_str(),&user.p));
        if(!user.p)return info(h,L"Не знайдено запису квоти.");
        LONGLONG used=0,limit=0,warning=0;
        ok(user->GetQuotaUsed(&used)); ok(user->GetQuotaLimit(&limit));
        ok(user->GetQuotaThreshold(&warning));
        wstring detail=volume+L"   "+account+L"\nЗайнято: "+amount(used)+L"\nЛіміт: "+amount(limit)
            +L"\nПоріг: "+amount(warning)+(DISKQUOTA_IS_ENFORCED(flags)?L"\nПримусове обмеження":L"\nЛише облік");
        if(!requested)return info(h,detail);
        if(!DISKQUOTA_IS_ENFORCED(flags))return info(h,L"Том працює лише в режимі обліку.");
        if((LONGLONG)requested<used || (LONGLONG)requested<warning)
            return info(h,L"Новий ліміт менший за зайнятий обсяг або поріг попередження.");
        detail+=L"\n\nУстановити "+amount(requested)+L" для цього користувача на ВСЬОМУ томі?";
        if(MessageBoxW(h,detail.c_str(),L"Підтвердження зміни NTFS",
                      MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)!=IDYES)return;
        ok(user->SetQuotaLimit((LONGLONG)requested,TRUE));
        info(h,L"Windows прийняла зміну. Перегляньте запис ще раз для перевірки.");
    }catch(HRESULT hr){
        wchar_t code[24]; swprintf(code,24,L"0x%08X",(unsigned)hr);
        info(h,wstring(L"Операція NTFS недоступна. Перевірте права, тип тому й запис користувача. Код ")+code);
    }
}
}
