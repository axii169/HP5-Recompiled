#pragma once
#include "normalize.h"
bool gameFile(const std::string& name){
    if(name=="default.xex"||name=="music.big")return true;
    if(!name.ends_with(".big"))return false;
    size_t i=name.starts_with("data")?4:name.starts_with("movies")?6:0;
    if(!i||name.size()>i+6)return false;
    for(;i<name.size()-4;++i)if(name[i]<'0'||name[i]>'9')return false;
    return true;
}
struct Source{
    Path input;
    bool iso;
    std::map<std::string,Slice> files;
    void add(std::string name,Slice file){
        for(char& c:name)if(c>='A'&&c<='Z')c+='a'-'A';
        if(gameFile(name)&&!files.emplace(name,file).second)
            throw Str(L"В источнике есть дубликаты игровых файлов.");
    }
    explicit Source(Path path):input(path),iso(!fs::is_directory(path)){
        if(iso)readImage();
        else for(auto& f:fs::directory_iterator(path)){
            if(!f.is_regular_file())continue;
            auto name=f.path().filename().u8string();
            add(std::string(name.begin(),name.end()),{f.path(),0,f.file_size()});
        }
        for(auto name:{"default.xex","data.big","movies.big","music.big"})
            if(!files.contains(name))throw L"В корне игры отсутствует "s+Path(name).wstring();
        auto xex=files.at("default.xex");
        if(xex.size<32||xex.size>64*1024*1024)throw Str(L"Некорректный размер default.xex.");
        auto h=xex.read(0,std::min<u64>(xex.size,65536));
        if(memcmp(h.data(),"XEX2",4))throw Str(L"Файл default.xex не является приложением Xbox 360.");
        u32 count=be32(&h[20]);
        for(u32 i=0;i<count&&24+8*i+8<=h.size();i++){
            auto p=&h[24+8*i];
            if(be32(p)!=0x40006)continue;
            u32 id=be32(p+4);
            if(u64(id)+16<=h.size()&&be32(&h[id+12])==0x45410819)return;
        }
        throw Str(L"Нужна Xbox 360-версия Harry Potter and the Order of the Phoenix (Title ID 45410819).");
    }
    void readImage(){
        auto size=fs::file_size(input);
        std::ifstream in(input,std::ios::binary);
        // XDVDFS volume descriptor is sector 32 relative to the game partition.
        const char sig[]="MICROSOFT*XBOX*MEDIA";
        Bytes block(chunk);
        for(u64 pos=65536;pos<size&&pos<512ull*1024*1024;pos+=chunk){
            in.seekg(pos);size_t count=std::min<u64>(chunk,size-pos);
            readBytes(in,block.data(),count);
            for(size_t j=0;j+2048<=count;j+=2048){
                auto p=block.data()+j;
                if(memcmp(p,sig,20)||memcmp(p+2028,sig,20))continue;
                u32 sector,len;memcpy(&sector,p+20,4);memcpy(&len,p+24,4);
                u64 base=pos+j-65536,start=base+2048ull*sector;
                if(!len||len>16*1024*1024||start+len>size)continue;
                Bytes table(len);in.seekg(start);readBytes(in,table.data(),len);
                files.clear();
                std::vector<u32> nodes{0};std::vector<bool> seen(len/4+1);
                while(!nodes.empty()){
                    auto idx=nodes.back();nodes.pop_back();
                    if(idx+14>len||seen[idx/4])throw Str(L"Повреждён каталог файлов ISO.");
                    seen[idx/4]=true;auto e=table.data()+idx;
                    uint16_t left,right;memcpy(&left,e,2);memcpy(&right,e+2,2);
                    if(left)nodes.push_back(left*4u);if(right)nodes.push_back(right*4u);
                    if(e[12]&16||idx+14+e[13]>len)continue;
                    u32 first,amount;memcpy(&first,e+4,4);memcpy(&amount,e+8,4);
                    u64 at=base+2048ull*first;
                    if(at+amount>size)continue;
                    add(std::string((const char*)e+14,e[13]),{input,at,amount});
                }
                if(files.contains("default.xex"))return;
            }
        }
        throw Str(L"В ISO не найден раздел Xbox 360 с default.xex. Можно указать распакованную папку.");
    }
    void copy(const Path& dest,Downloader fetch=download){
        fs::create_directories(dest);
        report(2,L"Чтение каталогов Xbox 360");
        auto xex=files.at("default.xex").all();
        std::ofstream out(dest/"default.xex",std::ios::binary);
        writeBytes(out,xex.data(),xex.size());out.close();check(bool(out));
        Catalog index;
        for(auto& [key,file]:files)if(key!="default.xex"){
            try{indexBig(index,file);}
            catch(...){throw L"Не удалось прочитать каталог "s+Path(key).wstring()+L". Проверьте целостность файла.";}
        }
        normalize(index,dest,fetch);
    }
};
Path detect(){
    for(auto& d:{root,root/L"Xbox360",root/L"assets"}){
        if(fs::is_regular_file(d/L"default.xex"))return d;
    }
    Path found;
    for(auto& e:fs::directory_iterator(root)){
        auto p=e.path();
        if((e.is_regular_file()&&(!_wcsicmp(p.extension().c_str(),L".iso")||!_wcsicmp(p.extension().c_str(),L".xiso")))||
           (e.is_directory()&&fs::is_regular_file(p/L"default.xex"))){
            if(!found.empty())return {};
            found=p;
        }
    }
    return found;
}
