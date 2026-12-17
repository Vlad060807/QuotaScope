#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shlobj.h>
#include <commdlg.h>
#include <thread>
#include "view.hpp"
#include "limits.hpp"
#include "demo.hpp"

using namespace dq;
namespace {
View ui;
std::atomic_bool stop{false},done{false};
std::thread worker;
Report pending;
string outcome;
bool closing=false;
HINSTANCE instance;
wstring volume;
Bytes input=0;

// Звичайне системне меню Windows з командами для клавіатури.
HMENU createMenuBar(){
    HMENU bar=CreateMenu();
    auto group=[&](const wchar_t* label){
        HMENU m=CreatePopupMenu();
        AppendMenuW(bar,MF_POPUP,reinterpret_cast<UINT_PTR>(m),label);
        return m;
    };
    auto file=group(L"&Файл");
    AppendMenuW(file,MF_STRING,Choose,L"Вибрати папку…\tCtrl+O");
    AppendMenuW(file,MF_STRING,Add,L"Додати файл…");
    AppendMenuW(file,MF_STRING,Export,L"Експорт CSV…\tCtrl+S");
    AppendMenuW(file,MF_SEPARATOR,0,nullptr);
    AppendMenuW(file,MF_STRING,Quit,L"Вихід\tAlt+F4");
    auto folder=group(L"&Каталог");
    AppendMenuW(folder,MF_STRING,Open,L"Відкрити\tEnter");
    AppendMenuW(folder,MF_STRING,Parent,L"Вгору\tBackspace");
    AppendMenuW(folder,MF_STRING,Root,L"Увесь каталог\tEnd");
    AppendMenuW(folder,MF_STRING,Refresh,L"Оновити\tF5");
    auto quota=group(L"&Квоти");
    AppendMenuW(quota,MF_STRING,Change,L"Задати квоту…\tCtrl+Q");
    AppendMenuW(quota,MF_STRING,Clear,L"Зняти квоту");
    AppendMenuW(quota,MF_SEPARATOR,0,nullptr);
    AppendMenuW(quota,MF_STRING,Native,L"Квота NTFS…");
    auto help=group(L"&Довідка");
    AppendMenuW(help,MF_STRING,DemoRun,L"Демонстрація\tF8");
    AppendMenuW(help,MF_STRING,About,L"Про програму\tF1");
    return bar;
}
void updateMenu(HMENU menu){
    bool ready=!ui.busy&&!ui.data.total.path.empty();
    auto enable=[&](int id,bool yes){
        EnableMenuItem(menu,id,MF_BYCOMMAND|(yes?MF_ENABLED:MF_GRAYED));
    };
    for(int id:{Add,Export,Root,Change,Native})enable(id,ready);
    enable(Choose,!ui.busy);enable(DemoRun,!ui.busy);
    enable(Open,ready&&ui.selected>=0);
    enable(Clear,ready&&ui.current().limit);
    const auto& path=ui.data.total.path;
    enable(Parent,ready&&path.parent_path()!=path);
    if(GetMenuState(menu,Refresh,MF_BYCOMMAND)!=UINT(-1)){
        ModifyMenuW(menu,Refresh,MF_BYCOMMAND|MF_STRING,Refresh,
                    ui.busy?L"Скасувати\tEsc":L"Оновити\tF5");
        enable(Refresh,ready||ui.busy);
    }
}
void repaint(HWND h){InvalidateRect(h,nullptr,FALSE);}
void start(HWND h,fs::path root,fs::path file={},fs::path target={}) {
    if(ui.busy)return;
    ui.busy=true; stop=false; done=false; outcome.clear(); pending={};
    repaint(h);
    try{
        worker=std::thread([=]{
            try{
                if(!file.empty()) outcome=copyChecked(file,target,readLimit,stop);
                pending=scan(root,stop);
                if(!pending.cancelled){
                    pending.total.limit=readLimit(root);
                    for(auto& r:pending.rows)r.limit=readLimit(r.path);
                }
            }catch(...){
                pending.cancelled=true;
                outcome="Помилка обліку. Перевірте доступ до папки та реєстру.";
            }
            done=true;
            PostMessageW(h,WM_APP+1,0,0);
        });
    }catch(...){ui.busy=false;ui.notice="Не вдалося створити потік.";}
}
fs::path choose(HWND h,bool folder) {
    Com<IFileOpenDialog> dlg;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dlg.p)))){
        info(h,L"Не вдалося створити діалог вибору.");return {};
    }
    DWORD flags=0; dlg->GetOptions(&flags);
    if(FAILED(dlg->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|
                    (folder?FOS_PICKFOLDERS:FOS_FILEMUSTEXIST)))) return {};
    if(FAILED(dlg->Show(h)))return {};
    Com<IShellItem> item; PWSTR path=nullptr;
    if(FAILED(dlg->GetResult(&item.p))||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&path)))return {};
    fs::path result(path);CoTaskMemFree(path);return result.lexically_normal();
}
INT_PTR CALLBACK form(HWND h,UINT msg,WPARAM w,LPARAM l) {
    if(msg==WM_INITDIALOG){
        SendDlgItemMessageW(h,301,EM_SETLIMITTEXT,9,0);
        if(l==102){
            SetDlgItemTextW(h,306,(L"Том   "+volume).c_str());
            wchar_t user[300]={},domain[300]={};
            DWORD count=300; GetUserNameW(user,&count);GetEnvironmentVariableW(L"USERDOMAIN",domain,300);
            SetDlgItemTextW(h,302,(*domain?wstring(domain)+L"\\"+user:wstring(user)).c_str());
        }else if(input)SetDlgItemInt(h,301,UINT(input/MiB),FALSE);
        return TRUE;
    }
    if(msg!=WM_COMMAND)return FALSE;
    int id=LOWORD(w);
    if(id==IDCANCEL){EndDialog(h,0);return TRUE;}
    if(id!=IDOK && id!=303 && id!=304)return FALSE;
    wchar_t txt[32]={},user[512]={};
    GetDlgItemTextW(h,301,txt,32);GetDlgItemTextW(h,302,user,512);
    wstring ws(txt);
    auto q=parseMiB(string(ws.begin(),ws.end()));
    if(id!=303&&q==0){info(h,L"Введіть додатне ціле число в МіБ.");return TRUE;}
    if(id==IDOK){input=q;EndDialog(h,1);}
    else if(!*user)info(h,L"Укажіть обліковий запис.");
    else ntfs(h,volume,user,id==303?0:q);
    return TRUE;
}
void action(HWND h,int a,bool dbl=false) {
    if(a==Quit){SendMessageW(h,WM_CLOSE,0,0);return;}
    if(a==About){
        info(h,L"Облік розмірів каталогів\n\nПодвійне клацання відкриває підкаталог. "
            L"Рядок «Увесь каталог» вибирає кореневу папку.\n\n"
            L"Локальна квота обмежує лише дію «Додати файл». "
            L"Квота NTFS стосується всього тому.\n\n"
            L"Ctrl+O — вибрати папку, F5 — оновити, Esc — скасувати обхід.");
        return;
    }
    if(ui.busy){if(a==Refresh)stop=true;return;}
    auto& data=ui.data;
    auto root=data.total.path;
    if(a==DemoRun){demonstrate(h,ui);return;}
    if(a==Choose){auto p=choose(h,true);if(!p.empty())start(h,p);return;}
    if(root.empty())return;
    if(a>=Item){
        if(a-Item>=int(data.rows.size()))return;
        ui.selected=a-Item;ui.reveal();
        if(dbl)start(h,ui.current().path);
    }
    if(a==Root||a==Prev||a==Next||a==DownRow||a==UpRow)ui.navigate(a);
    if(a==Refresh)start(h,root);
    if(a==Open&&ui.selected>=0)start(h,ui.current().path);
    if(a==Parent && root.has_parent_path())start(h,root.parent_path());
    auto& r=ui.current();
    if(a==Change||a==Clear) {
        if(a==Clear&&!r.limit)return;
        input=r.limit;
        if(a==Change&&DialogBoxParamW(instance,MAKEINTRESOURCEW(101),h,form,101)!=1)return;
        if(a==Clear){
            if(MessageBoxW(h,L"Зняти локальну квоту вибраної папки?",L"QuotaScope",MB_YESNO|MB_DEFBUTTON2)!=IDYES)return;
            input=0;
        }
        if(setLimit(r.path,input)){r.limit=input;ui.notice=input?"Локальну квоту збережено.":"Квоту папки знято.";}
        else info(h,L"Не вдалося записати налаштування.");
    }
    if(a==Native){
        wchar_t drive[32768]={};
        if(!GetVolumePathNameW(r.path.c_str(),drive,32768)||GetDriveTypeW(drive)!=DRIVE_FIXED){
            info(h,L"Виберіть папку на локальному фіксованому томі NTFS.");return;
        }
        volume=drive;
        DialogBoxParamW(instance,MAKEINTRESOURCEW(102),h,form,102);
    }
    if(a==Add){
        auto f=choose(h,false);
        if(!f.empty())start(h,root,f,r.path);
    }
    if(a==Export){
        wchar_t path[32768]=L"QuotaScope.csv";
        OPENFILENAMEW of{}; of.lStructSize=sizeof(of);of.hwndOwner=h;
        of.lpstrFilter=L"CSV (*.csv)\0*.csv\0";of.lpstrDefExt=L"csv";
        of.lpstrFile=path;of.nMaxFile=32768;
        of.Flags=OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
        if(GetSaveFileNameW(&of)){
            if(_wcsicmp(fs::path(path).extension().c_str(),L".csv")) info(h,L"Оберіть розширення .csv.");
            else ui.notice=saveCsv(data,path)?"Звіт CSV збережено.":"Не вдалося зберегти звіт.";
        }
    }
    repaint(h);
}
LRESULT CALLBACK window(HWND h,UINT m,WPARAM w,LPARAM l){
    RECT r{};GetClientRect(h,&r);
    auto point=[&]{return ui.hit(GET_X_LPARAM(l)*ui.width/std::max(1L,r.right),GET_Y_LPARAM(l)*ui.height/std::max(1L,r.bottom));};
    switch(m){
    case WM_GETMINMAXINFO:{
        auto lim=reinterpret_cast<MINMAXINFO*>(l);
        RECT size{0,0,W,H};AdjustWindowRect(&size,WS_OVERLAPPEDWINDOW,TRUE);
        lim->ptMinTrackSize={size.right-size.left,size.bottom-size.top};
        return 0;}
    case WM_SIZE:
        if(w!=SIZE_MINIMIZED)ui.resize(LOWORD(l),HIWORD(l));
        return 0;
    case WM_INITMENUPOPUP:
        if(!HIWORD(l))updateMenu(reinterpret_cast<HMENU>(w));
        return 0;
    case WM_COMMAND:action(h,LOWORD(w));return 0;
    case WM_CLOSE:
        if(ui.busy){stop=true;closing=true;}else DestroyWindow(h);
        return 0;
    case WM_DESTROY:PostQuitMessage(0);return 0;
    case WM_APP+1: case WM_TIMER:
        if(!ui.busy||!done)return 0;
        worker.join();ui.busy=false;
        if(closing){DestroyWindow(h);return 0;}
        if(!pending.cancelled){
            fs::path old=ui.current().path;
            ui.data=std::move(pending);ui.first=0;ui.selected=ui.data.rows.empty()?-1:0;
            if(old==ui.data.total.path)ui.selected=-1;
            for(int i=0;i<int(ui.data.rows.size());++i)if(ui.data.rows[i].path==old)ui.selected=i;
            ui.reveal();
            ui.notice=ui.data.total.errors?"Дані неповні. Перевірте права доступу.":"Аналіз завершено.";
        }else ui.notice="Скасовано. Попередній звіт збережено на екрані.";
        if(!outcome.empty())ui.notice=outcome;
        repaint(h);return 0;
    case WM_MOUSEMOVE:{
        int a=point();if(a!=ui.hover){ui.hover=a;repaint(h);}
        SetCursor(LoadCursorW(nullptr,a?IDC_HAND:IDC_ARROW));return 0;}
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        action(h,point(),m==WM_LBUTTONDBLCLK);return 0;
    case WM_MOUSEWHEEL:action(h,GET_WHEEL_DELTA_WPARAM(w)>0?Prev:Next);return 0;
    case WM_KEYDOWN:
        if(w==VK_F1)action(h,About);
        if(w==VK_UP)action(h,UpRow);
        if(w==VK_DOWN)action(h,DownRow);
        if(w==VK_PRIOR)action(h,Prev);
        if(w==VK_NEXT)action(h,Next);
        if(w==VK_END)action(h,Root);
        if(w==VK_HOME)action(h,Item);
        if(w=='S'&&GetKeyState(VK_CONTROL)<0)action(h,Export);
        if(w=='Q'&&GetKeyState(VK_CONTROL)<0)action(h,Change);
        if(w==VK_F8 && !(l&(1L<<30)))action(h,DemoRun);
        if(w==VK_F5&&!ui.busy)action(h,Refresh);
        if(w==VK_ESCAPE&&ui.busy)stop=true;
        if(w==VK_RETURN)action(h,Open);
        if(w==VK_BACK)action(h,Parent);
        if(w=='O' && GetKeyState(VK_CONTROL)<0)action(h,Choose);
        return 0;
    case WM_PAINT:{
        PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);ui.paint();
        BITMAPINFO b{};b.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        b.bmiHeader.biWidth=ui.width;b.bmiHeader.biHeight=-ui.height;b.bmiHeader.biPlanes=1;b.bmiHeader.biBitCount=32;
        SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,nullptr);
        StretchDIBits(dc,0,0,r.right,r.bottom,0,0,ui.width,ui.height,ui.pixels.data(),&b,DIB_RGB_COLORS,SRCCOPY);
        EndPaint(h,&ps);return 0;}
    default: return DefWindowProcW(h,m,w,l);
    }
}
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,PWSTR,int show){
    instance=inst;
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 1;
    wchar_t dir[MAX_PATH]={}; GetWindowsDirectoryW(dir,MAX_PATH);
    auto fonts=fs::path(dir)/L"Fonts";
    try{ui.fonts[0].load(fonts/L"segoeui.ttf");ui.fonts[1].load(fonts/L"segoeuib.ttf");}
    catch(...){info(nullptr,L"Не вдалося завантажити Segoe UI.");return 1;}
    WNDCLASSW wc{};wc.style=CS_DBLCLKS|CS_HREDRAW|CS_VREDRAW;wc.lpfnWndProc=window;
    wc.hInstance=inst;wc.lpszClassName=L"QuotaScopeApp";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);RegisterClassW(&wc);
    RECT rc{0,0,W,H}; AdjustWindowRect(&rc,WS_OVERLAPPEDWINDOW,TRUE);
    HWND h=CreateWindowW(wc.lpszClassName,L"Каталоги та квоти",WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,CW_USEDEFAULT,rc.right-rc.left,rc.bottom-rc.top,nullptr,createMenuBar(),inst,nullptr);
    if(!h)return 2;
    ui.notice="Готово.";
    SetTimer(h,1,300,nullptr); ShowWindow(h,show);
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    stop=true;if(worker.joinable())worker.join();CoUninitialize();return 0;
}
