// Build copy/literal patches from the earlier EU and US builds. The update
// contains no complete game executable and uses the existing kit for setup.
#include "common.h"
#include "kit-pack.h"

Bytes load(const Path& p){
    std::ifstream in(p,std::ios::binary);
    Bytes b(fs::file_size(p));readBytes(in,b.data(),b.size());return b;
}
void delta(const Path& eu,const Path& us,const Path& target,const Path& out){
    auto a=load(eu),b=load(us);
    const auto c=load(target),texts=load(target.parent_path()/"resources/texts.bin");
    // The installation sources already contain the compressed language data.
    // Reuse it in both patches instead of shipping two extra 10 MB literals.
    for(auto* base:{&a,&b})base->insert(base->end(),texts.begin(),texts.end());
    check(a.size()==b.size()&&a.size()<UINT32_MAX&&c.size()<UINT32_MAX);
    // Cover every four-byte boundary in the base. Don't copy fields
    // that differ by installation, build time, or object ordering.
    auto bucket=[](const unsigned char* p){
        u64 v;memcpy(&v,p,8);return (v*0x9E3779B185EBCA87ull)>>40;
    };
    std::vector<u32> offsets(1<<24,UINT32_MAX);
    for(size_t i=4096;i+12<=a.size();i+=4)
        if(!memcmp(&a[i],&b[i],12))offsets[bucket(&a[i])]=u32(i);
    std::ofstream patch(out,std::ios::binary);
    auto literal=[&](size_t start,size_t end){
        if(end==start)return;
        put(patch,u32(end-start));put(patch,UINT32_MAX);
        writeBytes(patch,c.data()+start,end-start);
    };
    size_t start=0,total=0;
    for(size_t i=0;i+12<=c.size();){
        size_t pos=offsets[bucket(&c[i])];
        if(pos==UINT32_MAX||memcmp(&a[pos],&c[i],12)){++i;continue;}
        while(i>start&&pos>4096&&a[pos-1]==c[i-1]&&a[pos-1]==b[pos-1]){--i;--pos;}
        literal(start,i);
        size_t n=12;
        while(pos+n<a.size()&&i+n<c.size()&&a[pos+n]==c[i+n]&&a[pos+n]==b[pos+n])++n;
        put(patch,u32(n));put(patch,u32(pos));total+=n;i+=n;start=i;
    }
    literal(start,c.size());patch.close();check(bool(patch));
    std::cout<<"Reused "<<total<<" / "<<c.size()<<" bytes\n";
}
int main()try{
    Path base="versions/0.6.6",build="work/language",old="work/kit/project";
    Path payload="work/release072/payload",runtime="work/release070/payload/rexgpu-xenos-d3d12.dll";
    check(!fs::exists(payload),"Use a fresh payload directory.");
    fs::create_directories(payload/"project/src");
    auto exe=build/"hp5.exe";
    delta(base/"Game/hp5.exe",base/"hp5-repeat.exe",exe,payload/"upgrade.bin");
    delta("work/build070/hp5.exe","work/language-base.exe",exe,payload/"language.bin");
    const auto prior=Path("work/release072/backup/dist/hp5.exe");
    delta(prior,"work/release072/eu071/hp5.exe",exe,payload/"voices.bin");
    const auto preview=Path("work/release071/backup/hp5-070-preview.exe");
    delta(preview,preview,exe,payload/"preview.bin");
    fs::copy_file(runtime,payload/runtime.filename());
    for(auto& it:fs::directory_iterator(build/"src")){
        auto p=it.path();
        check(it.is_regular_file()&&(p.extension()==".cpp"||p.extension()==".h"||p.extension()==".inc"||p.extension()==".in"));
        auto dest=Path("src")/p.filename();
        if(!fs::exists(old/dest)||checksum(old/dest)!=checksum(p))fs::copy_file(p,payload/"project"/dest);
    }
    for(auto name:{"CMakeLists.txt","resources/hp5.rc.in","resources/texts.bin"}){
        if(!fs::exists(old/name)||checksum(build/name)!=checksum(old/name)){
            fs::create_directories((payload/"project"/name).parent_path());
            fs::copy_file(build/name,payload/"project"/name);
        }
    }
    Path archive="work/release072/update.bin";kit(payload,archive);
    std::ofstream manifest("work/update072.h");
    auto asset=[&](const char* key,const Path& p){
        manifest<<"constexpr Asset "<<key<<"{"<<fs::file_size(p)<<",\""<<checksum(p)<<"\"};\n";
    };
    asset("updatedExe",exe);asset("updatedGPU",runtime);asset("updateArchive",archive);
    manifest<<"constexpr u64 oldExeSize="<<fs::file_size(base/"Game/hp5.exe")<<";\n";
    manifest<<"constexpr u64 original070Size="<<fs::file_size("work/build070/hp5.exe")<<";\n";
    manifest<<"constexpr u64 original071Size="<<fs::file_size(prior)<<";\n";
    asset("preview070",preview);
    manifest.close();check(bool(manifest));
    std::cout<<"Update: "<<fs::file_size(archive)<<" bytes\n";return 0;
}catch(std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
