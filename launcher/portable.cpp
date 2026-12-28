// Windowless RecompLauncher entry point. This target embeds only the layout
// table. Never run the standalone GUI, its downloader or its update checks.
#include "common.h"
#include "install.h"
#include "build_id.h"
#include <shellapi.h>
#include <optional>
#pragma comment(lib,"shell32.lib")

namespace {
void line(std::string text){
    text.push_back('\n');
    DWORD size{};
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),text.data(),DWORD(text.size()),&size,nullptr);
}

std::string utf8(const Str& text){
    int n=WideCharToMultiByte(CP_UTF8,0,text.c_str(),-1,nullptr,0,nullptr,nullptr);
    std::string bytes(n,'\0');
    if(n)WideCharToMultiByte(CP_UTF8,0,text.c_str(),-1,bytes.data(),n,nullptr,nullptr);
    if(n)bytes.pop_back();
    return bytes;
}

Path dataDirectory(const Path& install){
    wchar_t buf[32768]{};
    auto n=GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA",buf,32768);
    if(!n&&GetLastError()==ERROR_ENVVAR_NOT_FOUND)return install/"recompdata";
    check(n&&n<32768&&Path(buf).is_absolute(),"RECOMPLAUNCHER_DATA must be an absolute path.");
    return Path(buf).lexically_normal();
}

void directoryAt(const Path& dir){
    fs::create_directories(dir);
    DWORD flags=GetFileAttributesW(dir.c_str());
    check(flags!=INVALID_FILE_ATTRIBUTES&&!(flags&FILE_ATTRIBUTE_REPARSE_POINT),
          "Unexpected link in the HP5 data directory.");
}

// Win32 attribute queries can fail at MAX_PATH even when the compiler and
// std::filesystem can create the file. Use extended paths for our private
// tree, leaving paths passed to cmd.exe and the game in normal DOS form.
Path extended(const Path& path){
    const auto name=fs::absolute(path).lexically_normal().wstring();
    if(name.starts_with(L"\\\\?\\"))return name;
    if(name.starts_with(L"\\\\"))return L"\\\\?\\UNC\\"+name.substr(2);
    return L"\\\\?\\"+name;
}

void replaceFile(const Path& from,const Path& to){
    check(MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH),
          "Cannot replace a game file. Close the game and try again.");
}

std::string readLine(const Path& path){
    std::ifstream in(path);
    std::string value;
    std::getline(in,value);
    return value;
}

void stamp(const Path& path,const std::string& value){
    auto temp=stage/path.filename();
    std::ofstream out(temp);
    out<<value<<"\n";out.close();check(bool(out));
    replaceFile(temp,path);
}

// The launcher kills the whole process tree on cancel. Remove only a work
// directory we marked ourselves. Preserve the last good game on bad input.
void cleanStage(){
    const auto tree=extended(stage);
    if(!fs::exists(tree))return;
    directoryAt(tree);
    check(fs::is_empty(tree)||readLine(tree/".owned")=="hp5-setup-1",
          "Unexpected contents in cache/hp5-setup.");
    for(auto& item:fs::recursive_directory_iterator(tree)){
        const DWORD flags=GetFileAttributesW(item.path().c_str());
        check(flags!=INVALID_FILE_ATTRIBUTES,"Cannot read attributes in cache/hp5-setup.");
        check(!(flags&FILE_ATTRIBUTE_REPARSE_POINT),"Unexpected link in cache/hp5-setup.");
    }
    std::vector<Path> old;
    for(auto& item:fs::directory_iterator(tree))
        if(item.path().filename()!=".owned")old.push_back(item.path());
    for(const auto& item:old)fs::remove_all(item);
    fs::remove(tree/".owned");
    fs::remove(tree);
}

// This is a fast identity check for reruns. Source::copy independently
// validates every archive record and all output hashes before publishing.
std::string identity(const Source& source){
    Digest digest;
    for(auto& [name,file]:source.files){
        auto size=file.size;
        digest.add((unsigned char*)name.data(),name.size());
        digest.add(reinterpret_cast<unsigned char*>(&size),sizeof size);
        auto bytes=file.read(0,name=="default.xex"?size:std::min<u64>(size,32768));
        digest.add(bytes.data(),bytes.size());
    }
    return digest.finish();
}

bool retained(const Path& assets){
    if(!fs::is_regular_file(assets/"default.xex"))return false;
    for(int i=1;i<7;++i){
        auto file=assets/names[i];
        if(!fs::is_regular_file(file)||fs::file_size(file)!=expected[0][i].bytes)return false;
    }
    return readLine(assets/".xex")==checksum(assets/"default.xex");
}

bool complete(const Path& game){
    if(readLine(game/".hp5-ready")!=buildId||!fs::is_regular_file(game/"hp5.exe"))return false;
    std::ifstream list(game/".runtime");
    std::string name;
    size_t count=0;
    while(std::getline(list,name)){
        if(Path(name).filename()!=Path(name)||!fs::is_regular_file(game/name))return false;
        ++count;
    }
    return count>0;
}

int wrong(const std::string& reason){
    line("wrong-input game "+reason);
    return 20;
}

int prepare(const Path& install,const Path& game,const Path& input){
    cleanStage();
    const auto assets=game/"assets";
    std::optional<Source> source;
    std::string id;
    if(!input.empty()){
        try{
            source.emplace(input);
            id=identity(*source);
        }catch(...){
            return wrong("Choose the HP5 Xbox 360 ISO or extracted folder with default.xex and all BIG files (45410819).");
        }
    }
    const bool keep=retained(assets)&&(!source||id==readLine(assets/".source"));
    if(keep&&complete(game)){
        line("progress 1 Already built");
        return 0;
    }
    if(!keep&&!source)return wrong("Select a complete English Xbox 360 copy to rebuild the missing files.");
    check(fs::space(root).available>=((keep?8ull:22ull)<<30),"Free 22 GiB on the data drive before setup.");
    directoryAt(stage);
    {std::ofstream out(stage/".owned");out<<"hp5-setup-1\n";out.close();check(bool(out));}
    const auto kit=stage/"kit",project=stage/"build",fresh=stage/"assets";
    const auto archive=install/"hp5-build.hp5";
    line("progress 0.01 Checking portable build kit");
    check(fs::is_regular_file(archive)&&checksum(archive)==buildId,"Missing or damaged hp5-build.hp5. Reinstall the portable ZIP.");
    if(!keep){
        try{source->copy(fresh,nullptr);}
        catch(const Str& message){
            line(utf8(message));
            return wrong("Unsupported or incomplete disc. Use a clean US or European copy with English resources.");
        }
    }
    line("progress 0.40 Extracting offline compiler and runtime");
    unpack(archive,extended(kit),false);
    fs::rename(kit/"project",project);
    fs::create_directory(project/"assets");
    fs::copy_file((keep?assets:fresh)/"default.xex",project/"assets/default.xex");
    build(project,true);
    try{checkCode(project);}
    catch(const Str&){return wrong("The executable does not match the supported US or European game code.");}
    line("progress 0.90 Installing game and libraries");
    fs::remove(game/".hp5-ready");
    if(!keep){
        directoryAt(assets);
        fs::remove(assets/".xex");
        for(auto name:names)replaceFile(fresh/name,assets/name);
        stamp(assets/".source",id);
        stamp(assets/".xex",checksum(assets/"default.xex"));
    }
    std::string runtime;
    for(auto& item:fs::directory_iterator(kit/"runtime")){
        if(item.is_regular_file()&&item.path().extension()==".dll"){
            auto name=item.path().filename();
            replaceFile(item.path(),game/name);
            if(!runtime.empty())runtime+='\n';
            runtime+=name.string();
        }
    }
    stamp(game/".runtime",runtime);
    replaceFile(project/"hp5.exe",game/"hp5.exe");
    stamp(game/".hp5-ready",buildId);
    cleanStage();
    line("progress 1 Ready");
    return 0;
}

// Quote a single Windows argv entry, including backslashes before quotes.
Str quote(const Str& arg){
    Str result=L"\"";size_t slashes=0;
    for(auto c:arg){
        if(c==L'\\'){++slashes;continue;}
        if(c==L'"')result.append(slashes+1,L'\\');
        result.append(slashes,L'\\');slashes=0;result+=c;
    }
    return result+Str(2*slashes,L'\\')+L"\"";
}

int play(const Path& game,const Path& dlss,const Str& args){
    if(!complete(game)||!retained(game/"assets")){
        line("Run Easy Setup to prepare HP5 first.");
        return 21;
    }
    const auto dll=game/"nvngx_dlss.dll",tag=game/".managed-dlss";
    const bool owned=fs::is_regular_file(tag)&&fs::is_regular_file(dll)&&readLine(tag)==checksum(dll);
    if(!dlss.empty()&&fs::is_regular_file(dlss)&&(!fs::exists(dll)||owned)){
        const auto hash=checksum(dlss);
        if(!owned||hash!=readLine(tag)){
            auto tmp=game/".dlss-new";
            fs::remove(tmp);fs::copy_file(dlss,tmp);
            replaceFile(tmp,dll);
            std::ofstream out(tag);out<<hash<<"\n";out.close();check(bool(out));
        }
    }else if(owned){
        fs::remove(dll);fs::remove(tag);
    }
    auto exe=game/"hp5.exe";
    auto command=quote(exe.wstring())+args;
    STARTUPINFOW startup{sizeof startup};
    PROCESS_INFORMATION pi{};
    check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,game.c_str(),&startup,&pi),
          "Cannot start hp5.exe. Run Easy Setup again.");
    Handle process{pi.hProcess},thread{pi.hThread};
    WaitForSingleObject(pi.hProcess,INFINITE);
    DWORD code=1;GetExitCodeProcess(pi.hProcess,&code);
    return int(code);
}
} // namespace

void report(int percent,Str){
    const char* task=percent<21?"Reading Xbox 360 disc":percent<55?"Verifying game archives":
                     percent==55?"Generating game code":"Compiling HP5";
    line("progress 0."s+(percent<10?"0":"")+std::to_string(percent)+" "+task);
}

int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int)try{
    int count{};auto argv=CommandLineToArgvW(GetCommandLineW(),&count);check(argv!=nullptr);
    bool setup=false;
    Str args;Path input,dlss;
    for(int i=1;i<count;++i){
        Str arg=argv[i];
        if(arg==L"--prepare")setup=true;
        else if(arg==L"--game"&&i+1<count)input=argv[++i];
        else if(arg.starts_with(L"--game="))input=arg.substr(7);
        else if(arg.starts_with(L"--dlss="))dlss=arg.substr(7);
        else if(arg!=L"--play")args+=L" "+quote(arg);
    }
    LocalFree(argv);
    wchar_t path[32768];auto size=GetModuleFileNameW(nullptr,path,32768);check(size&&size<32768);
    auto install=Path(path).parent_path(),data=dataDirectory(install),game=data/"game";
    directoryAt(data);
    Handle lock{CreateFileW((data/".hp5-running").c_str(),GENERIC_WRITE|DELETE,0,nullptr,OPEN_ALWAYS,
                            FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr)};
    check(lock.h!=INVALID_HANDLE_VALUE,"Cannot lock the data folder. Close other copies of HP5.");
    root=data/"logs";stage=data/"cache/hp5-setup";
    directoryAt(root);directoryAt(data/"cache");directoryAt(game);
    if(setup||!input.empty()){
        const auto code=prepare(install,game,input);
        if(setup||code)return code;
    }
    return play(game,dlss,args);
}catch(const std::exception& e){
    line(e.what());return 1;
}catch(const Str& message){
    line(utf8(message));return 1;
}catch(...){
    line("Unexpected HP5 setup error.");return 1;
}
