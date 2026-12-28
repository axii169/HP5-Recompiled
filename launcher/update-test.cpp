#include "common.h"
#include "install.h"
void report(int,Str){}
void offline(const Str&,const Path&,u64,Transfer){check(false,"Unexpected download");}
int main()try{
    const Path base=fs::absolute("versions/0.6.6");
    for(bool us:{false,true}){
        root=fs::absolute("work/release072")/((us?"us-":"eu-")+std::to_string(GetCurrentProcessId()));
        auto game=root/"Game";
        check(fs::create_directory(root));
        fs::create_directories(game/"assets");
        auto src=us?fs::absolute("../hp5-recomp/assets"):base/"Game/assets";
        for(auto file:names)fs::copy_file(src/file,game/"assets"/file);
        fs::create_directory(game/"settings");
        fs::create_directory(game/"saves");
        std::ofstream(game/"saves/test")<<"keep";
        std::ofstream(game/"settings/hp5.toml")<<"[hp5]\ntext_language = 'en'\n";
        auto save=checksum(game/"saves/test"),settings=checksum(game/"settings/hp5.toml");
        fs::copy_file(us?base/"hp5-repeat.exe":base/"Game/hp5.exe",game/"hp5.exe");
        for(auto f:{renderer,"build.version"})fs::copy_file(base/"Game"/f,game/f);
        auto old=checksum(game/"hp5.exe"),gpu=checksum(game/renderer);
        auto unchanged=[&]{
            check(installedVersion(game)==previousVersion);
            check(checksum(game/"hp5.exe")==old&&checksum(game/renderer)==gpu);
            check(!fs::exists(stage));
        };
        // Hold the second destination open without delete sharing. The
        // first replacement must roll back and the version stay on 0.6.6.
        {
            Handle lock{CreateFileW((game/renderer).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr)};
            check(lock.h!=INVALID_HANDLE_VALUE);
            bool failed=false;
            try{upgrade(false,offline);}catch(const Str&){failed=true;}
            check(failed);unchanged();
        }
        // A different executable must require confirmation before any rebuild.
        fs::rename(game/"hp5.exe",game/"clean");
        std::ofstream(game/"hp5.exe")<<"custom";
        bool asks=false;
        try{upgrade(false,offline);}catch(const RebuildNeeded&){asks=true;}
        check(asks&&fs::file_size(game/"hp5.exe")==6);
        fs::remove(game/"hp5.exe");fs::rename(game/"clean",game/"hp5.exe");unchanged();
        upgrade(false,offline);
        check(installedVersion(game)==gameVersion&&matches(game/"hp5.exe",updatedExe)&&matches(game/renderer,updatedGPU));
        check(save==checksum(game/"saves/test")&&settings==checksum(game/"settings/hp5.toml"));
        bool refused=false;
        try{upgrade(false,offline);}catch(const Str&){refused=true;}
        check(refused&&!fs::exists(stage));
        auto useBuild=[&](const Path& exe,const char* version){
            fs::copy_file(exe,game/"hp5.exe",fs::copy_options::overwrite_existing);
            std::ofstream(game/"build.version")<<version<<"\n";
            upgrade(false,offline);
            check(installedVersion(game)==gameVersion&&matches(game/"hp5.exe",updatedExe));
            check(matches(game/renderer,updatedGPU)&&!fs::exists(stage));
            check(save==checksum(game/"saves/test")&&settings==checksum(game/"settings/hp5.toml"));
        };
        useBuild(us?"work/language-base.exe":"work/build070/hp5.exe",previous070);
        useBuild(us?"work/release072/backup/dist/hp5.exe":"work/release072/eu071/hp5.exe",previous071);
        if(us)useBuild("work/release071/backup/hp5-070-preview.exe",previous070);
        std::cout<<"0.7 and 0.7.1 to 0.7.2 without recompiling OK\n";
        std::cout<<(us?"US":"EU")<<" offline update, rollback, differing binary, saves, settings and repeat OK\n";
        // Only the private copies created above.
        fs::remove_all(root);
    }
    return 0;
}catch(const Str& error){std::cerr<<reinterpret_cast<const char*>(Path(error).u8string().c_str())<<std::endl;return 1;}
catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
