#pragma once
#include "core.hpp"
#define STB_TRUETYPE_IMPLEMENTATION
#include "vendor/stb_truetype.h"
#include <cmath>


namespace dq {
// Спільний буфер кадру для Win32 та відтворюваного контрольного запуску.
constexpr int W=888,H=432,RowH=27;
using Color=std::uint32_t;
constexpr Color ink=0x191919, white=0xffffff, face=0xf0f0f0, border=0xa0a0a0,
    grey=0x575757, grid=0xdadada, selectedBg=0xcde8ff, errorInk=0x9b1515;
struct Font {
    vector<unsigned char> buf; stbtt_fontinfo info{};
    void load(const fs::path& p) {
        std::ifstream f(p,std::ios::binary);
        buf.assign(std::istreambuf_iterator<char>(f),{});
        if(buf.empty() || !stbtt_InitFont(&info,buf.data(),0))
            throw std::runtime_error("font");
    }
};
enum Action {None,Choose,Refresh,Parent,Export,Native,Change,Clear,Add,Open,Prev,Next,Root,DemoRun,UpRow,DownRow,About,Quit,Item=100};
struct Hit { int x,y,w,h,id; };
struct View {
    Report data; int selected=-1,first=0,hover=0;
    bool busy=false; string notice;
    vector<Hit> hits;
    int width=W,height=H;
    vector<Color> pixels=vector<Color>(W*H);
    int capacity()const{return (height-216)/RowH;}
    void resize(int cx,int cy) {
        int w=std::clamp(cx,W,4096),h=std::clamp(cy,H,2160);
        if(w==width && h==height)return;
        width=w;height=h;pixels.resize(size_t(w)*h);
        reveal();
    }
    void reveal(){
        int cap=capacity();
        first=std::clamp(first,0,std::max(0,int(data.rows.size())-cap));
        if(selected<0)return;
        if(selected<first)first=selected;
        if(selected>=first+cap)first=selected-cap+1;
    }
    void navigate(int cmd) {
        int last=int(data.rows.size())-1;
        if(cmd==Root)selected=-1;
        if(cmd==UpRow)selected=selected<0?last:std::max(0,selected-1);
        if(cmd==DownRow)selected=selected<0?0:(selected==last?-1:selected+1);
        if(cmd==Next && first+capacity()<=last){
            selected=first+capacity();
            first=selected;
        }
        if(cmd==Prev && first>0)selected=first=std::max(0,first-capacity());
        if(last<0)selected=-1;
        reveal();
    }
    Font fonts[2];
    Row& current(){return selected<0?data.total:data.rows.at(selected);}
    int hit(int x,int y) const {
        for(auto& t:hits) if(x>=t.x&&x<t.x+t.w&&y>=t.y&&y<t.y+t.h)return t.id;
        return None;
    }
    void box(int x,int y,int w,int h,Color c) {
        if(w<1||h<1||x<0||x+w>width||y<0||y+h>height)return;
        for(int j=y;j<y+h;++j)
            std::fill_n(pixels.begin()+j*width+x,w,c);
    }
    void frame(int x,int y,int w,int h,Color edge,Color fill){
        box(x,y,w,h,edge);box(x+1,y+1,w-2,h-2,fill);
    }
    enum Align {Left,Center,Right};
    void text(int x,int y,const string& s,int px=15,Color c=ink,int bold=0,int maxw=900,Align align=Left) {
        auto f=&fonts[bold].info;
        float scale=stbtt_ScaleForMappingEmToPixels(f,float(px));
        auto advance=[&](int u){int a,l;stbtt_GetCodepointHMetrics(f,u,&a,&l);return a*scale;};
        vector<int> cp; float width=0;
        for(size_t i=0;i<s.size();) {
            unsigned u=(unsigned char)s[i++];
            if(u>=128) {
                int k=u<224?1:u<240?2:3;
                u&=127>>(k+1);
                while(k-- && i<s.size()) u=(u<<6)|((unsigned char)s[i++]&63);
            }
            if(width+advance(u)>maxw) {
                while(!cp.empty() && width+advance(8230)>maxw) {width-=advance(cp.back());cp.pop_back();}
                cp.push_back(8230); width+=advance(8230); break;
            }
            width+=advance(u); cp.push_back(u);
        }
        float cursor=x+(align==Center?(maxw-width)*.5f:align==Right?(maxw-width):0);
        for(int u:cp){
            int w,h,ox,oy;
            auto b=stbtt_GetCodepointBitmap(f,scale,scale,u,&w,&h,&ox,&oy);
            for(int j=0;j<h;j++) for(int i=0;i<w;i++){
                int X=int(cursor+.5)+ox+i,Y=y+oy+j;
                if(X<0||X>=this->width||Y<0||Y>=height)continue;
                auto& dst=pixels[Y*this->width+X]; unsigned a=b[j*w+i];
                auto mix=[&](int shift){return ((((dst>>shift)&255)*(255-a)+((c>>shift)&255)*a)/255)<<shift;};
                dst=mix(0)|mix(8)|mix(16);
            }
            stbtt_FreeBitmap(b,nullptr); cursor+=advance(u);
        }
    }
    void button(int x,int y,int w,int id,const string& caption,bool enabled=true) {
        bool active=enabled && (!busy||id==Refresh);
        if(active)hits.push_back({x,y,w,30,id});
        bool hot=active && hover==id;
        frame(x,y,w,30,hot?0x0078d7:active?0x929292:0xc7c7c7,hot?0xe4f2ff:active?0xe8e8e8:face);
        text(x,y+20,caption,15,active?ink:0x858585,0,w,Center);
    }
    static string remaining(const Row& r){
        if(!r.limit || r.errors || r.links)return "—";
        if(r.bytes>r.limit)return "−"+sizeText(r.bytes-r.limit);
        return sizeText(r.limit-r.bytes);
    }
    void paint() {
        hits.clear();box(0,0,width,height,face);
        const auto& t=data.total;
        const auto& list=data.rows;
        const int n=int(list.size()),cap=capacity(),end=std::min(n,first+cap);
        const bool loaded=!t.path.empty();
        text(12,31,"Папка");
        frame(66,10,width-420,29,border,white);
        text(74,30,loaded?t.path.u8string():"",15,ink,0,width-436);
        button(width-345,10,146,Choose,"Вибрати папку…");
        button(width-191,10,76,Parent,"Вгору",loaded && t.path.has_parent_path() && t.path!=t.path.parent_path());
        button(width-107,10,95,Refresh,busy?"Скасувати":"Оновити",loaded||busy);

        // Межі числових стовпців прив’язані до правого краю.
        const int cols[]={13,width-639,width-521,width-439,width-316,width-191,width-13};
        const int totalY=height-138;
        frame(12,50,width-24,totalY-50+33,border,white);
        box(13,51,width-26,29,0xf6f6f6);
        box(13,80,width-26,1,grid);
        auto cell=[&](int i,int y,const string& s,Color c,int weight=0){
            text(cols[i]+10,y,s,15,c,weight,cols[i+1]-cols[i]-20,i>0&&i<5?Right:Left);
        };
        const char* labels[]={"Назва папки","Розмір","Файлів","Квота","Залишок","Стан"};
        for(int i=0;i<6;++i){
            cell(i,71,labels[i],ink);
            if(i)box(cols[i],51,1,29,grid);
        }
        auto row=[&](const Row& a,int i,int y){
            bool total=i<0;
            int id=total?Root:Item+i, h=total?31:RowH;
            if(!busy)hits.push_back({13,y,width-26,h,id});
            bool chosen=selected==i;
            if(chosen||hover==id||total)
                box(13,y,width-26,h,chosen?selectedBg:hover==id?0xeaf5ff:0xf5f5f5);
            int base=y+(total?21:19);
            if(!total){
                box(23,y+7,8,4,0xcca14a);box(23,y+10,16,11,0xd7ae54);
                box(24,y+11,14,9,0xffda7b);
                text(48,base,name(a.path),15,ink,0,cols[1]-58);
            }else cell(0,base,"Увесь каталог",ink,1);
            cell(1,base,sizeText(a.bytes),ink,total);
            cell(2,base,to_string(a.files),ink);
            cell(3,base,a.limit?sizeText(a.limit):"—",ink);
            Color c=(a.limit&&a.bytes>a.limit)||a.errors?errorInk:ink;
            cell(4,base,remaining(a),c);
            cell(5,base,a.links&&!a.errors?"Є пропуски":state(a),c);
        };
        for(int i=first;i<end;++i)row(list[i],i,81+(i-first)*RowH);
        if(!n)text(13,80+(totalY-80)/2,busy?"Триває обхід…":loaded?"Немає доступних підкаталогів":"Виберіть папку для аналізу (Ctrl+O)",15,grey,0,width-26,Center);
        if(loaded){
            box(13,totalY, width-26,1,grid);row(t,-1,totalY+1);
            string summary=n?(t.errors||t.links?"Найбільша серед облікованих: ":"Найбільша папка: ")+name(list.front().path)+" ("+sizeText(list.front().bytes)+")":"";
            text(13,height-80,summary,15,ink,0,width-295);
            if(n>cap){
                text(width-310,height-80,to_string(first+1)+"–"+to_string(end)+" з "+to_string(n),14,grey,0,145,Right);
                button(width-154,height-101,72,Prev,"Назад",first>0);
                button(width-76,height-101,64,Next,"Далі",end<n);
            }
        }else button(12,height-101,174,DemoRun,"Демонстрація (F8)");
        button(12,height-64,135,Change,"Задати квоту…",loaded);
        button(155,height-64,123,Clear,"Зняти квоту",loaded && current().limit);
        button(293,height-64,141,Add,"Додати файл…",loaded);
        button(width-155,height-64,143,Export,"Експорт CSV…",loaded);
        box(0,height-25,width,1,0xc8c8c8);
        text(10,height-7,busy?"Обробка даних…":notice,14,ink,0,width-311);
        box(width-294,height-21,1,17,0xc8c8c8);
        text(width-282,height-7,"Помилок: "+to_string(t.errors),14,grey,0,115);
        box(width-160,height-21,1,17,0xc8c8c8);
        text(width-148,height-7,"Пропущено: "+to_string(t.links),14,grey,0,143);
    }
};
}
