#include "common.h"
#include "install.h"
void report(int,Str){}
int main(int argc,char** argv)try{
    root=fs::absolute("release");
    if(argc==3&&std::string(argv[1])=="--code"){
        checkCode(fs::absolute(argv[2]));
        std::cout<<"Generated modules match reference\n";
        return 0;
    }
    if(argc==4&&std::string(argv[1])=="--source"){
        auto out=fs::absolute(argv[3]);
        check(fs::create_directory(out));
        stage=out;
        Source source(fs::absolute(argv[2]));
        source.copy(out);
        std::cout<<"All normalized BIG hashes match reference\n";return 0;
    }
    if(argc==2&&std::string(argv[1])=="--online"){
        std::wcout<<github()<<L"/releases/latest"<<std::endl;
        try{
            auto version=latest();
            std::wcout<<(version.empty()?L"Up to date":version)<<std::endl;
            return 0;
        }catch(const Str& error){
            auto msg=fs::path(error).u8string();
            std::cerr<<reinterpret_cast<const char*>(msg.c_str())<<std::endl;
            return 2;
        }
    }
    check(releaseVersion(github()+L"/releases/tag/v0.7.3")==L"0.7.3");
    check(releaseVersion(github()+L"/releases/tag/v0.7.2").empty());
    check(releaseVersion(github()+L"/releases/tag/v0.7.1").empty());
    check(releaseVersion(github()+L"/releases/tag/v0.7.0").empty());
    check(releaseVersion(github()+L"/releases/tag/v0.6.6").empty());
    for(auto url:{github()+L"/releases",L"https://github.com/other/example/releases/tag/v2.0.0"s}){
        bool failed=false;try{releaseVersion(url);}catch(Str){failed=true;}check(failed);
    }
    check(newer(L"v0.6.6").empty()&&newer(L"0.5.9").empty());
    check(newer(L"v0.6.10").empty()&&newer(L"v1.0.0-beta")==L"1.0.0-beta");
    for(auto invalid:{L"",L"0.6",L"1.0.8/evil",L"v1.2.3.4",L"vv1.2.3"}){
        bool failed=false;try{newer(invalid);}catch(Str){failed=true;}check(failed);
    }
    root=fs::absolute("versions/0.6.6/packages");
    for(auto p:{kitPackage,localePackage,englishPackage}){
        check(packageURL(p)==github()+L"/releases/download/"+packageTag+L"/"+p.name);
        check(package(p,{L"Test",0,1},[](const Str&,const Path&,u64,Transfer){check(false);})==root/p.name);
    }
    root=fs::absolute("release");
    check(gameFile("data4.big")&&gameFile("movies2.big")&&!gameFile("../data.big"));
    check(gbName("game/localised/en-us.rpk")=="game/localised/en-gb.rpk");
    check(gbName("game.rpk")=="game.rpk");
    bool rejected=false;
    try{convert(Bytes{1,2},Bytes{2,0,0,0,1,0,0,0},2);}catch(const std::runtime_error&){rejected=true;}
    check(rejected);
    if(!detect().empty()&&!fs::is_directory(detect())){
        Source image(detect());check(image.iso);
        std::cout<<"Detected ISO: "<<image.files.size()<<" root game files\n";
    }
    std::cout<<"Package hashes and update parser OK\n";
    {
        root=fs::absolute("work");
        Staging scratch;
        for(int i=0;i<int(std::size(locale5::list));++i){
            if(i==locale5::index("ru"))continue;
            locale5::selected=i;
            auto pack=languagePackage([](const Str&,const Path&,u64,Transfer){check(false,"Unexpected download");});
            check(fs::file_size(pack)==3295074);
            check(checksum(pack)=="b0afd6fe7ce792638673abf456fb332e5f7ece29af6ccbd9e85c6526cb06bc07");
            writeInitialSettings(stage);
            locale5::Config config(stage/"settings/hp5.toml");
            check(config.text==i&&config.voice==0);
        }
        locale5::selected=locale5::index("ru");
        writeInitialSettings(stage);
        locale5::Config config(stage/"settings/hp5.toml");
        check(config.text==1&&config.voice==1);
        std::cout<<"Six language defaults and embedded Russian text OK\n";
    }
    root=fs::absolute("release");
    if(fs::exists("work/check.iso")){
        Source image("work/check.iso"),files("work/xbox");check(image.iso&&!files.iso);
        bool failed=false;
        try{Source wrong("work/test.iso");}catch(Str){failed=true;}
        check(failed);
        std::cout<<"XISO and invalid input OK\n";
    }
    return 0;
}catch(...){return 1;}
