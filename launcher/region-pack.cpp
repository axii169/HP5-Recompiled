// Developer tool. Build per-entry copy instructions for a known alternate pressing.
// No XEX or full data archives are included.
#include "common.h"
#include "big.h"
#include <sstream>
using namespace std;
u32 slot(const unsigned char* p){
    u64 x;memcpy(&x,p,8);return u32((x*0x9E3779B97F4A7C15ULL)>>43);
}
// Each command is (length, offset), or (length, UINT32_MAX, literal bytes).
Bytes delta(const Bytes& input,const Bytes& target){
    static vector<int> table(1<<21),used;
    for(int h:used)table[h]=0;
    used.clear();
    for(u32 i=0;i+16<=input.size();i+=16){
        u32 h=slot(&input[i]);if(!table[h])used.push_back(h);table[h]=int(i)+1;
    }
    Bytes out;
    auto word=[&](u32 value){auto p=(unsigned char*)&value;out.insert(out.end(),p,p+4);};
    u32 start=0;
    auto literals=[&](u32 end){
        if(end<=start)return;
        word(end-start);word(UINT32_MAX);out.insert(out.end(),target.begin()+start,target.begin()+end);
    };
    for(u32 i=0;i+16<=target.size();){
        int pos=table[slot(&target[i])]-1;
        if(pos<0||memcmp(&target[i],&input[pos],16)){++i;continue;}
        while(i>start&&pos>0&&input[pos-1]==target[i-1]){--i;--pos;}
        literals(i);u32 n=0;
        while(i+n<target.size()&&pos+n<input.size()&&input[pos+n]==target[i+n])++n;
        word(n);word(pos);i+=n;start=i;
    }
    literals(u32(target.size()));return out;
}
int wmain(int argc,wchar_t**argv)try{
    check(argc==2);Path us="../hp5-recomp/assets",eu=argv[1];
    Catalog other;
    for(auto& file:fs::directory_iterator(eu))
        if(file.path().extension()==".big")indexBig(other,{file.path(),0,file.file_size()});
    Path dest="work/region-patch.bin";
    ofstream out(dest,ios::binary);
    Path english="release/english-0.6.6.hp5";
    ofstream fallback(english,ios::binary);
    writeBytes(out,"HP5R01",6);
    u64 commands=0;
    for(int i=1;i<=6;++i){
        Path path=us/names[i];Slice f{path,0,fs::file_size(path)};
        auto h=header(f);put(out,u32(h.size()));writeBytes(out,h.data(),h.size());
        for(auto& e:directory(h,f.size)){
            auto data=f.read(e.offset,e.size);
            if(gbName(e.name)!=e.name)writeBytes(fallback,data.data(),data.size());
            auto& candidate=other.at(gbName(e.name)).front();
            auto alt=candidate.all();
            auto sha=hashBytes(data);writeBytes(out,sha.data(),64);
            if(alt==data){put(out,0u);continue;}
            put(out,u32(alt.size()));sha=hashBytes(alt);writeBytes(out,sha.data(),64);
            auto op=delta(alt,data);put(out,u32(op.size()));writeBytes(out,op.data(),op.size());
            commands+=op.size();
        }
        cout<<names[i]<<" patch bytes "<<commands<<endl;
    }
    out.close();fallback.close();check(bool(out)&&bool(fallback));
    ofstream manifest("work/region.h");
    manifest<<"constexpr Package englishPackage{L\"english-0.6.6.hp5\", "
            <<fs::file_size(english)<<", \""<<checksum(english)<<"\"};\n";
    manifest.close();check(bool(manifest));cout<<checksum(dest)<<endl;return 0;
}catch(std::exception& e){cerr<<e.what();return 1;}
