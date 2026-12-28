#pragma once
#include <map>
#include <cstring>

// All source offsets stay inside one validated ISO entry or one local BIG.
struct Slice{
    Path path;
    u64 at{},size{};
    Bytes read(u64 start,u64 length)const{
        check(start<=size && length<=size-start && length<=512ull*1024*1024);
        std::ifstream in(path,std::ios::binary);in.seekg(at+start);
        Bytes data(length);readBytes(in,data.data(),data.size());return data;
    }
    Bytes all()const{return read(0,size);}
};
std::string hashBytes(Bytes& bytes){
    Digest hash;hash.add(bytes.data(),bytes.size());return hash.finish();
}
u32 be32(const unsigned char* p){
    u32 value;memcpy(&value,p,4);return _byteswap_ulong(value);
}
struct Record{std::string name;u32 offset,size;};
std::vector<Record> directory(const Bytes& data,u64 size){
    if(data.size()<16 || (memcmp(data.data(),"BIGF",4)&&memcmp(data.data(),"BIG4",4)))
        throw Str(L"Не удалось прочитать заголовок архива BIG.");
    u32 count=be32(&data[8]),end=be32(&data[12]);
    check(end<=data.size()&&end>=16&&count<65536);
    size_t i=16;
    std::vector<Record> entries;
    for(u32 j=0;j<count;++j){
        check(i+9<=end);
        auto p=&data[i];u32 at=be32(p),n=be32(p+4);
        auto begin=(const char*)p+8;
        auto stop=(const char*)memchr(begin,0,end-i-8);
        check(stop&&stop>begin&&stop-begin<=1024&&at>=end&&at<=size&&n<=size-at);
        std::string name(begin,stop);
        for(char& c:name){if(c=='\\')c='/';else if(c>='A'&&c<='Z')c+='a'-'A';}
        entries.push_back({name,at,n});i+=9+name.size();
    }
    return entries;
}
Bytes header(const Slice& file){
    auto first=file.read(0,16);u32 n=be32(&first[12]);
    check(n>=16&&n<=16*1024*1024);return file.read(0,n);
}
using Catalog=std::map<std::string,std::vector<Slice>>;
void indexBig(Catalog& index,const Slice& f){
    for(auto& row:directory(header(f),f.size))
        index[row.name].push_back({f.path,f.at+row.offset,row.size});
}
std::string gbName(std::string key){
    size_t n=key.rfind("/en-us");
    if(n!=std::string::npos)key.replace(n,6,"/en-gb");
    return key;
}
