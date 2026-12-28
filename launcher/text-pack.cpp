// Build-time only. Extract the text-only delta from the verified local
// language package. Neither voice bank is linked into the launcher.
#include "common.h"
#include "install.h"
void report(int,Str){}
int main()try{
    auto path=Path("versions/0.6.6/packages")/localePackage.name;
    if(!fs::exists(path))path=Path("release")/localePackage.name;
    check(fs::file_size(path)==localePackage.bytes&&checksum(path)==localePackage.sha,
          "Unexpected locale package");
    std::ifstream in(path,std::ios::binary);
    char magic[6];readBytes(in,magic,6);check(!memcmp(magic,"HP5L01",6));
    skipLanguage(in);
    auto start=in.tellg();
    skipLanguage(in);
    auto bytes=in.tellg()-start;
    check(bytes>0&&bytes<4*1024*1024);
    in.seekg(start);
    std::ofstream out("work/ru-text.tmp",std::ios::binary);
    writeBytes(out,magic,6);transfer(in,out,bytes);
    out.close();check(bool(out));
    fs::rename("work/ru-text.tmp","work/ru-text.bin");
    std::cout<<"Russian text only: "<<bytes<<" bytes\n";
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
