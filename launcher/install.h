#pragma once
#include "language.h"
struct Asset{u64 bytes;const char* sha;};
struct Package{const wchar_t* name;u64 bytes;const char* sha;};
#include "manifest.h"
Path root,stage;
inline thread_local std::ofstream installLog;
void report(int progress,Str text);
#include "network.h"
#include "source.h"
void unpack(const Path& input,const Path& dest,bool showProgress=true){
    std::ifstream in(input,std::ios::binary);
    char magic[6];readBytes(in,magic,6);check(!memcmp(magic,"HP5K01",6));
    struct Decoder{
        DECOMPRESSOR_HANDLE h{};
        Decoder(){check(CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&h));}
        ~Decoder(){CloseDecompressor(h);}
    } dec;
    Bytes b(chunk),c(chunk);
    int last=-1;
    while(u32 len=get<u32>(in)){
        check(len<1024);
        std::u8string name(len,u8' ');readBytes(in,name.data(),len);
        Path rel(name);
        check(!rel.has_root_path()&&name.find(u8':')==name.npos);
        for(auto& part:rel)check(part!=".."&&part!=".");
        // Archive names use '/', which extended-length Win32 paths reject.
        auto file=(dest/rel).make_preferred();
        fs::create_directories(file.parent_path());
        std::ofstream out(file,std::ios::binary);
        u64 size=get<u64>(in);
        while(size){
            size_t n=std::min<u64>(chunk,size),written=0;
            auto bytes=get<u32>(in);check(bytes&&bytes<=n);
            readBytes(in,b.data(),bytes);
            if(bytes!=n)check(Decompress(dec.h,b.data(),bytes,c.data(),n,&written)&&written==n);
            writeBytes(out,bytes==n?b.data():c.data(),n);size-=n;
        }
        out.close();check(bool(out));
        int percent=40+int(u64(in.tellg())*14/kitPackage.bytes);
        if(showProgress&&percent!=last){report(percent,L"Подготовка компилятора и библиотек");last=percent;}
    }
    check(in.peek()==EOF);
}
// The service package is append-only. Section 2 is text over English
// audio. Sections 1 and 3 are the two layouts that require Russian audio.
void skipLanguage(std::istream& in){
    for(auto name:names){
        auto header=get<u32>(in);auto tail=get<u64>(in);
        check(header+tail<=localePackage.bytes && tail<=localePackage.bytes);
        in.seekg(header+tail,std::ios::cur);check(bool(in));
    }
}
enum class LocaleContent { All, Text, Voices };
void localize(const Path& pack,const Path& assets,const Path& output,LocaleContent content){
    std::ifstream in(pack,std::ios::binary);
    char magic[6];readBytes(in,magic,6);check(!memcmp(magic,"HP5L01",6));
    const bool textOnly=content==LocaleContent::Text;
    for(int l=textOnly?2:1;l<(textOnly?3:4);l++){
        if(content==LocaleContent::Voices&&l==2){skipLanguage(in);continue;}
        auto dest=output/languages[l];check(fs::create_directories(dest));
        for(int i=0;i<7;i++){
            Path src=(l==3?output/languages[1]:assets)/names[i],dst=dest/names[i];
            auto header=get<u32>(in);auto tail=get<u64>(in);
            if(i==0){
                check(!header&&!tail);
                std::error_code ec;fs::create_hard_link(src,dst,ec);
                if(ec)fs::copy_file(src,dst);
                continue;
            }
            u64 base=fs::file_size(src);
            check(header<=base&&base+tail==expected[l][i].bytes);
            if(!tail&&!header){
                check(expected[l][i].sha==std::string(expected[l==3?1:0][i].sha));
                std::error_code ec;fs::create_hard_link(src,dst,ec);
                if(!ec)continue;
            }
            report(80+(l-1)*5+i*5/7,L"Языковые файлы  ·  "+Path(languages[l]).wstring()+L"  /  "+dst.filename().wstring());
            std::ifstream original(src,std::ios::binary);original.seekg(header);
            std::ofstream out(dst,std::ios::binary);
            transfer(in,out,header);transfer(original,out,base-header);transfer(in,out,tail);
            out.close();check(bool(out));
            if(checksum(dst)!=expected[l][i].sha)throw Str(L"Не удалось проверить локализацию. Проверьте носитель.");
        }
    }
    check(in.peek()==EOF);
}
Path embeddedRussianText(){
    auto mod=GetModuleHandleW(nullptr);
    auto slot=FindResourceW(mod,MAKEINTRESOURCEW(112),RT_RCDATA);
    check(slot!=nullptr);
    auto size=SizeofResource(mod,slot);
    auto data=LockResource(LoadResource(mod,slot));check(data&&size>6);
    auto file=stage/"ru-text.bin";
    std::ofstream out(file,std::ios::binary);
    writeBytes(out,data,size);out.close();check(bool(out));
    return file;
}
struct Handle{
    HANDLE h;
    ~Handle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
};
void build(const Path& dir,bool portable=false){
    SECURITY_ATTRIBUTES sa{sizeof sa,nullptr,TRUE};
    Handle log{CreateFileW((root/L"build.log").c_str(),GENERIC_WRITE,FILE_SHARE_READ,&sa,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr)};
    check(log.h!=INVALID_HANDLE_VALUE);
    Handle nullIn{CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr)};
    STARTUPINFOW si{sizeof si};si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdOutput=si.hStdError=log.h;si.hStdInput=nullIn.h;
    PROCESS_INFORMATION pi{};
    MEMORYSTATUSEX mem{sizeof mem};GlobalMemoryStatusEx(&mem);
    auto jobs=std::clamp<DWORD>(std::min<DWORD>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS),DWORD(mem.ullAvailPhys/(1100ull<<20))),1,8);
    Str line=L"cmd.exe /d /c ..\\kit\\build-game.cmd "+std::to_wstring(jobs);
    if(portable)line+=L" portable";
    wchar_t systemDir[MAX_PATH];check(GetSystemDirectoryW(systemDir,MAX_PATH)!=0);
    check(CreateProcessW((Path(systemDir)/"cmd.exe").c_str(),line.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,dir.c_str(),&si,&pi),"Cannot start the local build.");
    Handle process{pi.hProcess},thread{pi.hThread};
    report(55,L"ReXGlue  ·  Генерация кода из default.xex");
    size_t before=0;
    while(WaitForSingleObject(pi.hProcess,700)==WAIT_TIMEOUT){
        auto path=dir/"out/build/win-amd64/CMakeFiles/hp5_recompiled.dir/Release/generated/default";
        std::error_code ec;size_t count=0;
        for(fs::directory_iterator it(path,ec);!ec&&it!=fs::directory_iterator();it.increment(ec))
            if(it->path().extension()==".obj")++count;
        if(count>before){
            report(56+int(std::min<size_t>(count,106)*23/106),L"Сборка игры  ·  скомпилировано модулей: "+std::to_wstring(count));
            before=count;
        }
    }
    DWORD rc=1;GetExitCodeProcess(pi.hProcess,&rc);
    if(rc||!fs::is_regular_file(dir/"hp5.exe")){
        if(portable)throw std::runtime_error("Compilation failed. See logs/build.log under the game's RecompLauncher data folder.");
        throw Str(L"Ошибка сборки. Подробности в build.log рядом с лаунчером.");
    }
}
#include "upgrade.h"
bool russianLauncher(){return locale5::selected==locale5::index("ru");}
Path languagePackage(Downloader fetch){
    if(!russianLauncher())return embeddedRussianText();
    return package(localePackage,{L"Русская озвучка",31,39},fetch);
}
void writeInitialSettings(const Path& game){
    fs::create_directory(game/"settings");
    std::ofstream config(game/"settings/hp5.toml");
    config<<"[hp5]\ntext_language = '"<<locale5::list[locale5::selected].code
          <<"'\nvoice_language = '"<<(russianLauncher()?"ru":"en")<<"'\n";
    config.close();check(bool(config));
}
// A lightweight install may acquire the two missing layouts later. Build
// them off to the side and never replace existing game files or settings.
bool needsVoices(const Path& game){
    std::error_code ec;
    return russianLauncher()&&fs::is_regular_file(game/"english-audio-only",ec);
}
void addVoices(Downloader fetch=download){
    auto game=root/"Game",assets=game/"assets";
    if(!needsVoices(game))return;
    if(fs::space(root).available<(14ull<<30))throw Str(L"Для установки озвучки нужно 14 ГиБ свободного места.");
    Staging cleanup;
    auto dest=stage/"voices";
    report(1,L"Проверка игровых файлов");
    for(auto dir:{game,assets}){
        DWORD flags=GetFileAttributesW(dir.c_str());
        check(flags!=INVALID_FILE_ATTRIBUTES&&!(flags&FILE_ATTRIBUTE_REPARSE_POINT));
    }
    for(int i=1;i<7;++i)check(matches(assets/names[i],expected[0][i]));
    auto lang=languagePackage(fetch);
    localize(lang,assets,dest,LocaleContent::Voices);
    // Recover from an interrupted commit only if the layout is intact.
    for(int l:{1,3}){
        auto dir=assets/languages[l];
        if(!fs::exists(dir))fs::rename(dest/languages[l],dir);
        else{
            check(!(GetFileAttributesW(dir.c_str())&FILE_ATTRIBUTE_REPARSE_POINT));
            for(int i=0;i<7;++i)
                check(checksum(dir/names[i])==checksum(dest/languages[l]/names[i]));
        }
    }
    check(fs::remove(game/"english-audio-only"));
    report(100,L"Русская озвучка установлена");
}
void install(Path path,Downloader fetch=download){
    if(fs::exists(root/L"Game"))throw Str(L"Папка Game уже существует. Установка в неё запрещена во избежание потери данных.");
    if(root.wstring().size()>88)throw Str(L"Слишком длинный путь. Выберите более короткое имя папки для лаунчера.");
    report(1,L"Проверка версии Xbox 360");
    Source source(path);
    auto required=22ull<<30;
    if(fs::space(root).available<required)throw Str(L"Для установки нужно 22 ГиБ свободного места.");
    Staging cleanup;
    auto kit=stage/"kit",project=stage/"build",game=stage/"Game",data=game/"assets";
    source.copy(data,fetch);
    auto tools=package(kitPackage,{L"Инструменты сборки",22,russianLauncher()?30:39},fetch);
    auto lang=languagePackage(fetch);
    report(40,L"Распаковка инструментов сборки");
    unpack(tools,kit);
    overlayKit(kit,extractUpdate());
    fs::rename(kit/"project",project);
    fs::create_directories(project/"assets");
    fs::copy_file(data/"default.xex",project/"assets/default.xex");
    build(project);
    checkCode(project);
    localize(lang,data,data,russianLauncher()?LocaleContent::All:LocaleContent::Text);
    if(!russianLauncher()){
        std::ofstream marker(game/"english-audio-only");marker<<"1\n";marker.close();check(bool(marker));
    }
    report(96,L"Подготовка к первому запуску");
    for(auto& item:fs::directory_iterator(kit/"runtime"))
        if(item.is_regular_file()&&item.path().extension()==".dll")fs::rename(item.path(),game/item.path().filename());
    fs::rename(project/"hp5.exe",game/"hp5.exe");
    writeInitialSettings(game);
    stampGame(game);
    fs::rename(game,root/"Game");
    report(100,L"Установка завершена");
}
