// Offline import from an Xbox 360 European disc. Build with the distribution
// src and work include paths. Run from hp5-recomp with the ISO path as argv[1].
#include "common.h"
#include "install.h"
#include <set>
void report(int,Str){}
using namespace std;
u32 word(const Bytes& d,size_t at){
    check(at<=d.size() && d.size()-at>=4);return be32(d.data()+at);
}
void patch(Bytes& d,size_t at,u32 x){
    check(at+4<=d.size());x=_byteswap_ulong(x);memcpy(d.data()+at,&x,4);
}
void add(Bytes& d,u32 x){d.resize(d.size()+4);patch(d,d.size()-4,x);}
void append(Bytes& d,const Bytes& src,size_t at=0,size_t n=SIZE_MAX){
    check(at<=src.size());if(n==SIZE_MAX)n=src.size()-at;check(n<=src.size()-at);
    d.insert(d.end(),src.begin()+at,src.begin()+at+n);
}
Bytes decode(const Bytes& in){
    check(word(in,0)>>16==0x15fb);size_t expected=word(in,2),i=6;
    check(expected<=128<<20);Bytes out;out.reserve(expected);
    for(;;){
        unsigned cmd=in.at(i++),n=0,len=0,dist=0;
        if(cmd>=0xfc)n=cmd&3;
        else if(cmd>=0xe0)n=(cmd-0xdf)*4;
        else{
            unsigned a=in.at(i++);
            if(cmd>=0xc0){
                unsigned b=in.at(i++);n=cmd&3;len=((cmd&12)<<6)+in.at(i++)+5;
                dist=((cmd&16)<<12)+(a<<8)+b+1;
            }else if(cmd>=0x80){
                n=a>>6;len=(cmd&63)+4;dist=((a&63)<<8)+in.at(i++)+1;
            }else{n=cmd&3;len=((cmd&28)>>2)+3;dist=((cmd&96)<<3)+a+1;}
        }
        check(out.size()+n+len<=expected);append(out,in,i,n);i+=n;
        if(cmd>=0xfc)break;
        check(dist<=out.size());
        while(len--){auto b=out[out.size()-dist];out.push_back(b);}
    }
    check(out.size()==expected);return out;
}
Bytes encode(const Bytes& in){
    Bytes b{0x15,0xfb};add(b,in.size());size_t i=0;
    while(in.size()-i>=4){
        size_t n=min<size_t>(112,(in.size()-i)&~size_t(3));
        b.push_back(0xdf+n/4);append(b,in,i,n);i+=n;
    }
    b.push_back(0xfc+in.size()-i);append(b,in,i);return b;
}
struct Pack{
    struct Item{size_t row,start,size;string name;};
    Bytes d;vector<Item> items;size_t data=0;
    explicit Pack(const Bytes& b):d(decode(b)){
        check(word(d,0)==0x5354524d);
        for(size_t i=8;i<d.size();){
            auto n=word(d,i+4);check(n>=8&&n<=d.size()-i);
            if(word(d,i)==0x44415441)data=i;
            if(word(d,i)==0x41475250)for(size_t j=i+8;j<i+n;){
                auto m=word(d,j+4);check(m>=8&&m<=i+n-j);
                if(word(d,j)==0x41534554){
                    size_t p=word(d,j+32);
                    auto end=find(d.begin()+min(p,d.size()),d.end(),0);check(end!=d.end());
                    string name(d.begin()+p,end);name.erase(0,name.find_last_of("\\/")+1);
                    for(auto& c:name)c=tolower((unsigned char)c);
                    items.push_back({j,word(d,j+24),word(d,j+28),name});
                }
                j+=m;
            }
            i+=n;
        }
        check(data>0);
        sort(items.begin(),items.end(),[](auto& a,auto& b){return a.start<b.start;});
    }
    Bytes read(const Item& a)const{Bytes v;append(v,d,a.start,a.size);return v;}
    Bytes rewrite(const map<size_t,Bytes>& edits)const{
        Bytes out;size_t prev=data+8;append(out,d,0,prev);
        for(auto& a:items){
            check(a.start>=prev);append(out,d,prev,a.start-prev);
            auto start=out.size();
            if(edits.contains(a.row))append(out,edits.at(a.row));else append(out,d,a.start,a.size);
            patch(out,a.row+24,start);patch(out,a.row+28,out.size()-start);
            prev=a.start+a.size;out.resize(out.size()+((prev-out.size())&127));
        }
        append(out,d,prev);patch(out,4,out.size());patch(out,data+4,out.size()-data);
        auto b=encode(out);check(decode(b)==out);return b;
    }
};

using Tags=map<u32,Bytes>;
struct Line{u32 id;Tags tags;};
constexpr u32 sub=0x53554232,mul=0x4d554c32;
map<u32,Line> lines(const Bytes& d){
    auto n=word(d,0);check(n%12==0&&n<=d.size());map<u32,Line> result;
    for(u32 i=0;i<n;i+=12){
        auto at=word(d,i);if(at==UINT32_MAX||result.contains(at))continue;
        check(at>=n&&at<d.size()&&word(d,at+8)==at+12);
        auto& l=result[at];l.id=word(d,at);size_t p=at+16;
        for(u32 j=0;j<word(d,at+12);++j){
            auto k=word(d,p),size=word(d,p+4);check(!l.tags.contains(k));
            append(l.tags[k],d,p+8,size);p+=size+8;
        }
        check(p==at+12+word(d,at+4));
    }
    return result;
}
size_t matched,unmatched;
Bytes mix(const Bytes& voice,const Bytes& text,const string& code){
    map<u32,Tags> translations;
    for(auto& [offset,l]:lines(text)){
        for(auto tag:{sub,mul})if(l.tags.contains(tag))translations[l.id][tag]=l.tags.at(tag);
    }
    Bytes out;append(out,voice,0,word(voice,0));map<u32,u32> offsets;
    auto records=lines(voice);
    for(auto& [offset,line]:records){
        auto& tags=line.tags;
        if(translations.contains(line.id)){
            ++matched;auto t=translations.at(line.id);
            if(t.contains(sub)&&tags.contains(sub))patch(t[sub],0,word(tags[sub],0));
            tags.erase(sub);tags.erase(mul);tags.insert(t.begin(),t.end());
        }else if(tags.contains(sub)||tags.contains(mul)){
            // Some regional banks omit a map hint or short reactions.
            ++unmatched;
            u16string fallback;
            if(code=="de-de"&&line.id==0x7b989554)
                fallback=u"Er müsste auf der Karte des Rumtreibers sein. Sieh nach, wo er ist, dann gehen wir zu ihm.";
            else if(code=="fr-fr"){
                switch(line.id){
                    case 0x5a6eace2:case 0xb32f3aff:fallback=u"Ouah !";break;
                    case 0xe22e69:case 0x1b4c40b8:case 0x1b4c40be:case 0x1b4c40bc:
                    case 0x247865ad:case 0xd98604b0:case 0xeae18086:case 0xeae18085:
                    case 0xeae18083:fallback=u"Aïe !";break;
                }
            }
            check(!fallback.empty()&&tags.at(sub).size()>=4);
            auto& v=tags.at(sub);v.resize(4);fallback.push_back(0);
            for(auto c:fallback){v.push_back(c>>8);v.push_back(c&255);}
            while(v.size()%4)v.push_back(0);
        }
        u32 at=out.size();offsets[offset]=at;
        add(out,line.id);add(out,0);add(out,at+12);add(out,tags.size());
        for(auto& [tag,b]:tags){add(out,tag);add(out,b.size());append(out,b);}
        patch(out,at+4,out.size()-at-12);
    }
    for(size_t i=0;i<word(voice,0);i+=12)if(offsets.contains(word(voice,i)))patch(out,i,offsets.at(word(voice,i)));
    auto verify=lines(out);check(verify.size()==records.size());
    for(auto& [at,line]:records){
        auto& v=verify.at(offsets.at(at));check(v.id==line.id&&v.tags==line.tags);
    }
    return out;
}
void compressBlock(ofstream& out,Bytes& data){
    COMPRESSOR_HANDLE h{};check(CreateCompressor(COMPRESS_ALGORITHM_MSZIP,nullptr,&h));
    SIZE_T n=0;Compress(h,data.data(),data.size(),nullptr,0,&n);check(n>0);
    Bytes packed(n);check(Compress(h,data.data(),data.size(),packed.data(),n,&n));CloseCompressor(h);
    u32 size=data.size(),len=n;writeBytes(out,&size,4);writeBytes(out,&len,4);writeBytes(out,packed.data(),n);
}
int wmain(int argc,wchar_t**argv)try{
    check(argc==2);Source source(argv[1]);Catalog eu;
    for(auto& [k,f]:source.files)if(k.ends_with(".big"))indexBig(eu,f);
    ofstream out("resources/texts.bin",ios::binary);writeBytes(out,"HP5T01",6);
    for(string code:{"de-de","fr-fr","es-es","it-it"})for(string voice:{"en","ru"}){
        auto root=Path("assets")/(voice=="ru"?"ru":"");
        Source base(root);matched=unmatched=0;size_t total=0;
        Bytes block;writeBytes(out,code.data(),2);writeBytes(out,voice.data(),2);
        for(u32 file=1;file<=3;++file){
            auto f=base.files.at(names[file]);auto h=header(f);
            auto entries=directory(h,f.size);size_t row=16;Bytes tail;
            for(auto& e:entries){
                auto field=row;row+=e.name.size()+9;
                if(!e.name.ends_with("/en-us.rpk")||e.name.find("/carrousels/audio/")!=string::npos)continue;
                auto key=e.name.substr(0,e.name.size()-9)+code+".rpk";
                check(eu.contains(key)&&eu.at(key).size()==1);
                Pack target(f.read(e.offset,e.size)),src(eu.at(key)[0].all());
                map<size_t,Bytes> edits;
                for(auto& a:target.items){
                    bool speech=a.name.ends_with("_s.dat");
                    if(!speech&&!a.name.ends_with(".ltx")&&!a.name.ends_with(".xfn")&&!a.name.ends_with(".gly")&&!a.name.ends_with(".fmp"))continue;
                    auto it=find_if(src.items.begin(),src.items.end(),[&](auto& b){
                        return speech?b.name.ends_with("_s.dat"):b.name==a.name;
                    });
                    check(it!=src.items.end());
                    edits[a.row]=speech?mix(target.read(a),src.read(*it),code):src.read(*it);
                }
                check(!edits.empty());auto replacement=target.rewrite(edits);
                Pack verified(replacement);
                for(auto& a:verified.items)if(edits.contains(a.row))check(verified.read(a)==edits.at(a.row));
                tail.resize(tail.size()+((0-f.size-tail.size())&32767));
                patch(h,field,f.size+tail.size());patch(h,field+4,replacement.size());append(tail,replacement);++total;
            }
            if(tail.empty())continue;
            check(f.size+tail.size()<=UINT32_MAX);
            u32 end=f.size+tail.size();memcpy(h.data()+4,&end,4);
            auto original=header(f);
            add(block,file);add(block,f.size);add(block,h.size());add(block,tail.size());
            append(block,original);append(block,h);append(block,tail);
        }
        cout<<code<<" + "<<voice<<": "<<total<<" packs, "<<matched<<" subtitles, "<<unmatched<<" supplemented, "<<block.size()<<" bytes"<<endl;
        check(total==11&&matched>1000);compressBlock(out,block);
    }
    out.close();check(bool(out));
}catch(const Str& s){wcerr<<s;return 1;}catch(exception& e){cerr<<e.what();return 1;}
