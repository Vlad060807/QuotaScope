#include "../src/view.hpp"
#include <iostream>
#include <chrono>
using namespace dq;
int passed=0;
void test(bool good,string what){
    if(!good)throw std::runtime_error(what);
    std::cout<<++passed<<". PASS  "<<what<<"\n";
}
void create(const fs::path& p,Bytes size){
    if(p.has_parent_path())fs::create_directories(p.parent_path());
    std::ofstream f(p,std::ios::binary); f.seekp(size-1); f.put(0);f.close();
    if(!f) throw std::runtime_error("fixture");
}
void capture(View& ui,string file) {
    ui.paint(); std::ofstream f(file+".ppm",std::ios::binary);
    f<<"P6\n"<<W<<" "<<H<<"\n255\n";
    for(auto c:ui.pixels){f.put(c>>16);f.put(c>>8);f.put(c);}
}
int main(int argc,char** argv) {
    if(argc!=3){std::cerr<<"Usage: check regular.ttf bold.ttf";return 2;}
    View ui; ui.fonts[0].load(argv[1]); ui.fonts[1].load(argv[2]);
    auto scratch=fs::path("run-"+to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if(!fs::create_directory(scratch))return 2;
    auto base=fs::current_path();
    fs::current_path(scratch);
    fs::path root=fs::u8path("Demo"),video=root/fs::u8path("Відео");
    fs::path file="Extra.bin";
    create(video/"Clip.bin",12*MiB);create(video/"Archive"/"Part.bin",6*MiB);
    create(root/fs::u8path("Фото")/"A.bin",7*MiB);create(root/fs::u8path("Фото")/"B.bin",2*MiB);
    create(root/fs::u8path("Документи")/"Text.bin",3*MiB);create(root/"Index.bin",MiB);
    fs::create_directories(root/fs::u8path("Порожня"));create(file,2*MiB);
    std::atomic_bool stop{false};
    ui.data=scan(root,stop); auto& t=ui.data.total;auto& rows=ui.data.rows;
    test(t.bytes==31*MiB && t.files==6 && t.errors==0,"total 32505856 B; 6 files");
    test(rows.size()==4 && rows[0].path==video && rows[0].bytes==18*MiB,"largest 18874368 B");
    test(rows[1].bytes==9*MiB && rows[2].bytes==3*MiB && !rows[3].bytes,"9, 3, 0 MiB");
    ui.selected=0; ui.notice="Аналіз завершено.";
    capture(ui,"../01");
    test(ui.hit(77,94)==Item && ui.hit(45,H-51)==Change,"click targets");
    auto& r=rows[0];
    test(state(r)=="Без квоти" && fits(r,MiB),"no limit");
    r.limit=20*MiB;
    test(state(r)=="Увага" && fits(r,2*MiB) && !fits(r,2*MiB+1),"90%, exact fit and one byte over");
    ui.notice="Локальну квоту збережено.";capture(ui,"../02");
    test(saveCsv(ui.data,"../Example.csv"),"CSV write");
    std::ifstream csv("../Example.csv",std::ios::binary);string all((std::istreambuf_iterator<char>(csv)),{});
    test(all.find("18874368;2;20971520;Увага")!=string::npos,"CSV values");
    r.limit=18*MiB;test(state(r)=="Вичерпано"&&!fits(r,1),"100%");
    r.limit=16*MiB;test(state(r)=="Перевищено" && r.bytes-r.limit==2*MiB,"over by 2 MiB");
    auto get=[&](fs::path p)->Bytes{return p==video?r.limit:0;};
    ui.notice=copyChecked(file,video,get,stop);
    test(ui.notice.find("Недостатньо")==0&&!fs::exists(video/file),"copy blocked");
    capture(ui,"../03");
    r.limit=20*MiB;
    test(copyChecked(file,video,get,stop)=="Файл скопійовано." && scan(root,stop).total.bytes==33*MiB,"copy accepted");
    test(copyChecked(file,video/"Archive",get,stop).find("Недостатньо")==0,"ancestor limit");
    r.limit=0;test(copyChecked(file,video,get,stop)!="Файл скопійовано.","no overwrite");
    test(!parseMiB("0")&&!parseMiB("")&&!parseMiB("-2")&&!parseMiB("1.2")&&!parseMiB("1234567890")&&parseMiB("20")==20*MiB,"input validation");
    test(scan("missing",stop).total.errors==1,"missing folder");
    stop=true;test(scan(root,stop).cancelled,"cancellation");stop=false;
    create("tie/A/a",8); create("tie/B/b",8);
    test(scan("tie",stop).rows.front().path.filename()=="A","tie by path");
    create("large/A/x",Bytes(5)*1024*MiB+1);
    test(scan("large",stop).total.bytes==Bytes(5)*1024*MiB+1,"64-bit size");
    std::error_code ec;fs::create_directory_symlink(fs::absolute(root),video/"loop",ec);
    if(!ec){
        auto x=scan(root,stop);
        test(x.total.links==1&&x.total.bytes==33*MiB,"cycle skipped");
    }else std::cout<<"SKIP symlink\n";
    ui.data=scan(root,stop); ui.selected=0; ui.first=0;
    ui.paint();
    test(ui.hit(50,H-125)==Root && ui.hit(175,H-51)==None,"total row and disabled remove action");
    auto& v=ui.current(); v.links=0; v.bytes=18*MiB; v.limit=20*MiB;
    test(View::remaining(v)=="2 МіБ","positive balance");
    v.limit=16*MiB;
    test(View::remaining(v)=="−2 МіБ","negative balance");
    v.errors=1;
    test(View::remaining(v)=="—","unknown balance");
    ui.data.rows.resize(24); ui.navigate(Next);
    test(ui.selected==8 && ui.first<=8 && ui.first+ui.capacity()>8,"page navigation");
    ui.navigate(Root); ui.navigate(UpRow); ui.resize(1320,680); ui.paint();
    test(ui.selected==23 && ui.first+ui.capacity()==24 && ui.hit(50,ui.height-125)==Root,"selection after resize");
    fs::current_path(base);fs::remove_all(scratch);
    std::cout<<passed<<" passed\n";
}
