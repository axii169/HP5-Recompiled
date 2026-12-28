// Prepare an isolated build tree using the public 0.7.2 release as a
// data source. Both the host and launcher are compiled from this checkout.
#include "launcher/common.h"
#include "launcher/install.h"

void report(int,Str){}

namespace {
const Path inputs = "inputs", output = "out", kit = output/"kit";
const Path project = output/"project", resources = project/"resources";

void copyInput(const Path& from,const Path& to){
    fs::create_directories(to.parent_path());
    fs::copy_file(from,to,fs::copy_options::overwrite_existing);
}

struct Resources {
    HMODULE module;
    explicit Resources(const Path& path)
        :module(LoadLibraryExW(fs::absolute(path).c_str(),nullptr,
                               LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE|LOAD_LIBRARY_AS_IMAGE_RESOURCE)){
        check(module!=nullptr,"Cannot open launcher resources");
    }
    ~Resources(){ FreeLibrary(module); }
    void extract(int id,const Path& dest)const{
        auto r=FindResourceW(module,MAKEINTRESOURCEW(id),RT_RCDATA);
        check(r!=nullptr,"Missing release resource");
        auto data=LockResource(LoadResource(module,r));
        check(data!=nullptr);
        std::ofstream out(dest,std::ios::binary);
        writeBytes(out,data,SizeofResource(module,r));
        out.close();check(bool(out));
    }
};
}

int main(int argc,char** argv)try{
    const bool game=argc==2&&std::string(argv[1])=="game";
    auto archive=inputs/kitPackage.name,launcher=inputs/"HP5.Launcher.exe";
    check(matches(launcher,{21616640,"b91418c546753b3356a86316542a91f5332af81b5843d95daeddb2deea373518"}),
          "Place the official v0.7.2 HP5.Launcher.exe in inputs/");
    check(matches(archive,{kitPackage.bytes,kitPackage.sha}),"Missing or invalid inputs/kit-0.6.6.hp5");
    if(game)check(fs::is_regular_file(inputs/"default.xex"),"Supply inputs/default.xex from your Xbox 360 copy");
    fs::create_directories(output);
    if(!fs::exists(kit/"ready")){
        std::cout<<"Extracting toolchain..."<<std::endl;
        unpack(archive,kit,false);
        std::ofstream marker(kit/"ready");marker<<"0.6.6\n";marker.close();check(bool(marker));
    }
    Resources release(launcher);
    release.extract(107,output/"region-patch.bin");
    release.extract(108,output/"update.bin");
    release.extract(109,output/"hogwarts.jpg");
    release.extract(110,output/"wordmark.png");
    release.extract(112,output/"ru-text.bin");
    check(matches(output/"update.bin",updateArchive));
    auto delta=output/"payload";
    unpack(output/"update.bin",delta,false);
    check(matches(delta/renderer,updatedGPU));
    for(auto name:{"hp5.ico","achievement-unlocked.wav"})
        copyInput(kit/"project/resources"/name,resources/name);
    if(!game)return 0;
    // Only take data and third-party dependencies from the packages. Never
    // copy their CMakeLists, host .cpp files or generated game code.
    copyInput(delta/"project/resources/texts.bin",resources/"texts.bin");
    copyInput(delta/"project/src/hp5_pc_keys.inc",project/"src/hp5_pc_keys.inc");
    for(auto name:{"src/ui/overlay/image_decode.cpp","src/ui/overlay/image_decode.h","thirdparty/stb/stb_image.h"}){
        const auto rel=Path("local/rexglue-source")/name;
        copyInput(kit/"project"/rel,project/rel);
    }
    for(auto name:{"CMakeLists.txt","CMakePresets.json","hp5_manifest.toml"})
        copyInput(name,project/name);
    for(const auto& item:fs::directory_iterator("src")){
        auto file=item.path();
        if(item.is_regular_file()&&(file.extension()==".cpp"||file.extension()==".h"||file.filename()=="version.h.in"))
            copyInput(file,project/"src"/file.filename());
    }
    copyInput("src/hp5.rc.in",resources/"hp5.rc.in");
    copyInput(inputs/"default.xex",project/"assets/default.xex");
    copyInput("launcher/build-game.cmd",kit/"build-game.cmd");
    copyInput("launcher/utf8.manifest",kit/"utf8.manifest");
    for(const auto& item:fs::directory_iterator(kit/"runtime"))
        if(item.path().extension()==".dll")copyInput(item.path(),output/"game"/item.path().filename());
    copyInput(delta/renderer,output/"game"/renderer);
    return 0;
}catch(const std::exception& e){
    std::cerr<<e.what()<<std::endl;return 1;
}catch(const Str& e){
    std::wcerr<<e<<std::endl;return 1;
}
