// Developer integration test. Only the HTTP transport is replaced.
#include "common.h"
#include "install.h"

std::vector<Str> requested;
Path fixtures;
int previous=-1;
void report(int percent,Str){
    check(previous<=percent,"Progress went backwards");
    previous=percent;
    std::cout<<percent<<"%"<<std::endl;
}
void fixture(const Str& url,const Path& dest,u64 bytes,Transfer){
    check(dest.parent_path()==stage&&dest.extension()==".part");
    auto name=dest.stem();
    check(url==github()+L"/releases/download/"+packageTag+L"/"+name.wstring());
    check(bytes==fs::file_size(fixtures/name));
    requested.push_back(name.wstring());
    std::cout<<"GET "<<name.string()<<std::endl;
    fs::copy_file(fixtures/name,dest);
}
int main(int argc,char**argv)try{
    const bool ru=argc>1&&std::string(argv[1])=="ru";
    locale5::selected=locale5::index(ru?"ru":"en");
    fixtures=fs::absolute("versions/0.6.6/packages");
    root=fs::absolute("release");auto iso=detect();check(!iso.empty()&&fs::is_regular_file(iso));
    root=fs::absolute("work")/("delivery-"+std::to_string(GetCurrentProcessId()));
    check(fs::create_directory(root));
    struct Scratch{
        Path own;
        ~Scratch(){
            std::error_code ec;
            if(own.parent_path()==fs::absolute("work")&&own.filename().string().starts_with("delivery-"))
                fs::remove_all(own,ec);
        }
    } scratch{root};
    stage=root/"scratch";check(fs::create_directory(stage));
    bool rejected=false;
    try{
        package(englishPackage,{L"Test",0,1},[](const Str&,const Path& dest,u64,Transfer){
            std::ofstream(dest)<<"bad";
        });
    }catch(const Str&){rejected=true;}
    check(rejected&&!fs::exists(stage/englishPackage.name));
    fs::remove(stage/(Str(englishPackage.name)+L".part"));
    previous=-1;
    Source translated(fs::absolute("../hp5-recomp/assets/ru"));
    translated.copy(stage/"assets",fixture);
    check(requested==std::vector<Str>{englishPackage.name});
    std::cout<<"Translated source restored, english requested exactly once"<<std::endl;
    fs::remove_all(stage);
    requested.clear();previous=-1;
    Source invalid(iso);invalid.files.erase("movies2.big");
    bool failed=false;
    try{invalid.copy(root/"invalid",fixture);}catch(const Str&){failed=true;}
    check(failed&&requested.empty());
    fs::remove_all(root/"invalid");
    std::cout<<"Incomplete source rejected without downloading"<<std::endl;
    previous=-1;
    install(iso,fixture);
    std::vector<Str> required{kitPackage.name};
    if(ru)required.push_back(localePackage.name);
    check(requested==required);
    check(fs::exists(root/"Game/hp5.exe")&&!fs::exists(stage));
    check(matches(root/"Game"/renderer,updatedGPU));
    check(installedVersion(root/"Game")==gameVersion);
    auto exe=root/"Game/hp5.exe";
    auto image=Slice{exe,0,fs::file_size(exe)}.all();
    const wchar_t label[]=L"Цвета как в фильме";
    auto start=reinterpret_cast<const unsigned char*>(label);
    check(std::search(image.begin(),image.end(),start,start+sizeof(label)-2)!=image.end());
    for(auto& file:fs::directory_iterator(root))check(file.path().extension()!=".hp5");
    std::cout<<"EU install OK, no package files retained"<<std::endl;
    auto game=root/"Game",assets=game/"assets";
    auto config=locale5::preference(root,true);
    auto key=std::string(ru?"ru":"en");
    check(locale5::read(config).find("voice_language = '"+key+"'")!=std::string::npos);
    check(locale5::Config(config).current()==locale5::selected);
    check(fs::exists(assets/languages[2]));
    for(int l:{1,3})check(fs::exists(assets/languages[l])==ru);
    requested.clear();
    if(!ru){
        for(int i:{0,2,3,4,5}){
            locale5::save(root,true,i);
            addVoices(fixture);
            check(!needsVoices(game)&&requested.empty());
        }
        locale5::save(root,true,1);
        check(needsVoices(game));
        auto before=checksum(config);
        previous=-1;
        bool aborted=false;
        try{addVoices([](const Str&,const Path&,u64,Transfer){throw Str(L"offline");});}
        catch(const Str& error){aborted=error==L"offline";}
        check(aborted&&needsVoices(game)&&!fs::exists(stage)&&!fs::exists(assets/languages[1]));
        previous=-1;
        addVoices(fixture);
        check(requested==std::vector<Str>{localePackage.name});
        check(checksum(config)==before);
        requested.clear();
    }
    addVoices(fixture);
    check(requested.empty()&&!needsVoices(game));
    for(int l=1;l<=3;++l)for(int i=1;i<7;++i)check(matches(assets/languages[l]/names[i],expected[l][i]));
    std::cout<<(ru?"Russian installation":"English installation and optional voices")<<" OK, all BIG hashes verified"<<std::endl;
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
catch(const Str& error){std::cerr<<reinterpret_cast<const char*>(Path(error).u8string().c_str())<<std::endl;return 1;}
