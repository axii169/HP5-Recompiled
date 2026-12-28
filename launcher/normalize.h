#pragma once
#include "big.h"
#include <sstream>
#include "region.h"

// This resource contains only the reference directories, per-record hashes
// and short EU -> reference copy/literal instructions, never an executable.
std::istringstream layout(){
    auto module=GetModuleHandleW(nullptr);
    auto info=FindResourceW(module,MAKEINTRESOURCEW(107),RT_RCDATA);
    check(info!=nullptr);
    auto data=LockResource(LoadResource(module,info));check(data!=nullptr);
    return std::istringstream(std::string((const char*)data,SizeofResource(module,info)));
}
std::string readHash(std::istream& s){
    std::string h(64,' ');readBytes(s,h.data(),h.size());return h;
}
Bytes convert(const Bytes& data,const Bytes& ops,u32 size){
    Bytes out;out.reserve(size);
    for(size_t i=0;i<ops.size();){
        check(ops.size()-i>=8);
        u32 n,pos;memcpy(&n,&ops[i],4);memcpy(&pos,&ops[i+4],4);i+=8;
        check(n>0&&n<=size-out.size());
        if(pos==UINT32_MAX){
            check(n<=ops.size()-i);out.insert(out.end(),ops.data()+i,ops.data()+i+n);i+=n;
        }else{
            check(pos<data.size()&&n<=data.size()-pos);
            out.insert(out.end(),data.data()+pos,data.data()+pos+n);
        }
    }
    check(out.size()==size);return out;
}
void normalize(const Catalog& files,const Path& dest,Downloader fetch){
    auto plan=layout();
    char magic[6];readBytes(plan,magic,6);check(!memcmp(magic,"HP5R01",6));
    struct Missing{int archive;u32 offset,size;u64 source;};
    std::vector<Missing> missing;
    u64 fallbackAt=0;
    Bytes zeros(32768);
    for(int i=1;i<7;++i){
        auto name=Path(names[i]);
        report(2+i*2,L"Проверка ресурсов  ·  "+name.wstring());
        u32 n=get<u32>(plan);check(n>=16&&n<=32768);
        Bytes h(n);readBytes(plan,h.data(),n);
        auto output=dest/name;
        std::ofstream out(output,std::ios::binary);writeBytes(out,h.data(),n);
        for(auto& row:directory(h,expected[0][i].bytes)){
            auto original=readHash(plan);u32 variantSize=get<u32>(plan);
            Bytes ops;std::string variant;
            if(variantSize){
                variant=readHash(plan);u32 count=get<u32>(plan);check(count<=1024*1024);
                ops.resize(count);readBytes(plan,ops.data(),count);
            }
            auto gb=gbName(row.name);
            bool language=gb!=row.name;
            Bytes content;
            auto find=[&](const std::string& key){
                auto it=files.find(key);if(it==files.end())return false;
                for(auto& item:it->second){
                    if(item.size!=row.size&&item.size!=variantSize)continue;
                    auto data=item.all();auto hash=hashBytes(data);
                    if(hash==original){content=std::move(data);return true;}
                    if(variantSize&&hash==variant){content=convert(data,ops,row.size);return true;}
                }
                return false;
            };
            bool matched=find(row.name)||(language&&find(gb));
            if(!matched){
                if(!language)throw L"В этом издании отличается или отсутствует ресурс "s+Path(row.name).wstring()+
                    L". Нужна другая версия игры или поддержка именно этого издания.";
                // Defer all network access until every non-language record has passed.
                missing.push_back({i,row.offset,row.size,fallbackAt});
            }
            if(language)fallbackAt+=row.size;
            u64 at=out.tellp();check(at<=row.offset&&row.offset-at<=zeros.size());
            writeBytes(out,zeros.data(),row.offset-at);
            if(matched)writeBytes(out,content.data(),content.size());
            else out.seekp(u64(row.offset)+row.size);
        }
        out.close();check(bool(out));
    }
    check(fallbackAt==englishPackage.bytes&&plan.peek()==EOF);
    if(!missing.empty()){
        if(!fetch)throw Str(L"This disc is missing original English resources. Supply a complete US or European English Xbox 360 copy.");
        auto english=package(englishPackage,{L"Английские ресурсы",15,20},fetch);
        std::ifstream src(english,std::ios::binary);
        for(const auto& part:missing){
            std::fstream dst(dest/names[part.archive],std::ios::binary|std::ios::in|std::ios::out);
            dst.seekp(part.offset);src.seekg(part.source);
            transfer(src,dst,part.size);dst.close();check(bool(dst));
        }
    }
    report(21,L"Проверка собранных архивов");
    for(int i=1;i<7;++i){
        if(checksum(dest/names[i])!=expected[0][i].sha)
            throw L"Не удалось подтвердить целостность архива "s+Path(names[i]).wstring();
    }
}
void checkCode(const Path& project){
    // ReXGlue 0.13.1 on a clean project generates identical C++ for US and EU.
    // Unknown pressings must agree on every module before anything is launched.
    std::vector<Path> paths;
    for(auto& f:fs::directory_iterator(project/"generated/default"))
        if(f.path().extension()==".cpp")paths.push_back(f.path());
    std::sort(paths.begin(),paths.end());
    Digest digest;
    for(auto& file:paths){
        auto bytes=Slice{file,0,fs::file_size(file)}.all();
        digest.add(bytes.data(),bytes.size());
    }
    if(digest.finish()!="1c304b8a6d1dac66c026b4f2ab5a2001ee7e81db9ba0eb1987e2cbec9cde5828")
        throw Str(L"Код этого издания отличается от проверенных версий. Для него нужно проверить адреса игровых правок.");
}
