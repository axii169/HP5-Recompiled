#pragma once
#include "language.h"
#include <objidl.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <wrl/client.h>
#include <cwctype>
#pragma comment(lib,"shlwapi.lib")
#pragma comment(lib,"xmllite.lib")

namespace releases {
using Microsoft::WRL::ComPtr;
constexpr size_t maxFeed=2<<20;
constexpr std::array<unsigned,3> firstVersion{0,7,0};
struct Item {
    Str tag,version,date;
    std::vector<Str> notes;
};
using List=std::vector<Item>;

ComPtr<IStream> stream(const void* bytes,size_t count){
    ComPtr<IStream> result;
    result.Attach(SHCreateMemStream(static_cast<const BYTE*>(bytes),static_cast<UINT>(count)));
    check(result.Get()!=nullptr);
    return result;
}
Bytes resource(int which){
    auto mod=GetModuleHandleW(nullptr);
    auto h=FindResourceW(mod,MAKEINTRESOURCEW(which),RT_RCDATA);
    check(h!=nullptr);
    auto ptr=static_cast<const BYTE*>(LockResource(LoadResource(mod,h)));
    check(ptr!=nullptr);
    return Bytes(ptr,ptr+SizeofResource(mod,h));
}

Str dateLabel(const Str& iso){
    static const wchar_t* months[]={L"января",L"февраля",L"марта",L"апреля",L"мая",L"июня",
        L"июля",L"августа",L"сентября",L"октября",L"ноября",L"декабря"};
    unsigned y=0,m=0,d=0;
    if(swscanf_s(iso.c_str(),L"%4u-%2u-%2u",&y,&m,&d)!=3||m<1||m>12||d<1||d>31)return {};
    if(locale5::selected!=1)return iso.substr(0,10);
    return std::to_wstring(d)+L" "+months[m-1]+L" "+std::to_wstring(y);
}
Str clean(Str text){
    Str out;out.reserve(text.size());
    bool space=false;
    for(auto ch:text){
        if(iswspace(ch)||ch==0xa0||ch<32){space=true;continue;}
        if(space&&!out.empty())out+=L' ';
        out+=ch;space=false;
    }
    return out;
}

// Treat GitHub's HTML as inert text. Neither links nor embedded images in release notes are opened.
std::vector<Str> changes(const Str& html){
    std::vector<Str> lines;
    Str row;bool inCode=false;
    auto flush=[&]{
        auto s=clean(row);row.clear();
        if(s.empty())return;
        if(s==L"What’s new"||s==L"What's new"||s==L"Changes"||
           s==L"Что изменилось"||s==L"Что нового"||s==L"Список изменений"||s.starts_with(L"В этой версии доступны")){
            lines.clear();if(!s.starts_with(L"В этой версии доступны"))return;
        }
        if(s.starts_with(L"SHA-256"))return;
        const std::pair<Str,Str> escapes[]={{L"&lt;",L"<"},{L"&gt;",L">"},{L"&quot;",L"\""},{L"&#39;",L"'"},
            {L"&#x27;",L"'"},{L"&nbsp;",L" "},{L"&amp;",L"&"}};
        for(auto& [from,to]:escapes)
            for(size_t i=0;(i=s.find(from,i))!=Str::npos;i+=to.size())s.replace(i,from.size(),to);
        lines.push_back(std::move(s));
    };
    for(size_t i=0;i<html.size();){
        if(html[i]!=L'<'){if(!inCode)row+=html[i];++i;continue;}
        auto end=html.find(L'>',i);
        if(end==Str::npos)break;
        auto name=html.substr(i+1,end-i-1);
        auto sep=name.find_first_of(L" \t\r\n");
        if(sep!=Str::npos)name.resize(sep);
        if(name==L"pre"){flush();inCode=true;}
        if(name==L"/pre")inCode=false;
        if(name==L"li"||name==L"/li"||name==L"/p"||name==L"br"||name==L"br/"||
           name.starts_with(L"/h")||name==L"/div"||name==L"/tr")flush();
        i=end+1;
    }
    flush();
    if(lines.empty())lines.push_back(L"No release notes available.");
    return lines;
}

List parse(const Bytes& data){
    check(!data.empty()&&data.size()<=maxFeed);
    auto src=stream(data.data(),data.size());
    ComPtr<IXmlReader> xml;
    check(SUCCEEDED(CreateXmlReader(__uuidof(IXmlReader),reinterpret_cast<void**>(xml.GetAddressOf()),nullptr)));
    check(SUCCEEDED(xml->SetProperty(XmlReaderProperty_DtdProcessing,DtdProcessing_Prohibit)));
    check(SUCCEEDED(xml->SetProperty(XmlReaderProperty_MaxElementDepth,24)));
    check(SUCCEEDED(xml->SetInput(src.Get())));
    Str field,link,stamp,published,title,body;
    auto value=[&]{LPCWSTR v=nullptr;UINT n=0;check(SUCCEEDED(xml->GetValue(&v,&n)));return Str(v?v:L"",n);};
    const auto prefix=github()+L"/releases/tag/";
    List entries;
    bool isFeed=false,inEntry=false;
    XmlNodeType kind;HRESULT hr;
    while((hr=xml->Read(&kind))==S_OK){
        UINT depth=0;check(SUCCEEDED(xml->GetDepth(&depth)));
        if(kind==XmlNodeType_Element||kind==XmlNodeType_EndElement){
            LPCWSTR local=nullptr;check(SUCCEEDED(xml->GetLocalName(&local,nullptr)));
            Str name=local;
            if(kind==XmlNodeType_Element){
                if(depth==0)isFeed=name==L"feed";
                if(depth==1&&name==L"entry"){
                    field.clear();link.clear();stamp.clear();published.clear();title.clear();body.clear();
                    inEntry=!xml->IsEmptyElement();
                }
                if(inEntry&&depth==2){
                    field=name;
                    if(name==L"link"&&xml->MoveToAttributeByName(L"href",nullptr)==S_OK){
                        auto href=value();
                        if(href.starts_with(prefix))link=href;
                        xml->MoveToElement();
                    }
                    if(xml->IsEmptyElement())field.clear();
                }
            }else if(depth==3)field.clear(); // XmlLite counts the closing element in its depth.
            else if(inEntry&&depth==2&&name==L"entry"){
                inEntry=false;
                if(!link.starts_with(prefix))continue;
                auto tag=link.substr(prefix.size());
                // Validate with the same version syntax as the updater, ignoring packages-v*.
                try{if(versionParts(tag)<firstVersion)continue;}catch(const Str&){continue;}
                if(std::any_of(entries.begin(),entries.end(),[&](auto& e){return e.tag==tag;}))continue;
                Str version=tag.substr(tag.starts_with(L"v")?1:0);
                bool beta=title.find(L"beta")!=Str::npos||version.ends_with(L"-beta");
                if(version.ends_with(L"-beta"))version.resize(version.size()-5);
                if(version.ends_with(L".0"))version.resize(version.size()-2);
                if(beta)version+=L" beta";
                entries.push_back({tag,version,dateLabel(published.empty()?stamp:published),changes(body)});
            }
        }else if(inEntry&&depth==3&&(kind==XmlNodeType_Text||kind==XmlNodeType_CDATA)){
            if(field==L"title")title+=value();
            if(field==L"published")published+=value();
            if(field==L"updated")stamp+=value();
            if(field==L"content")body+=value();
        }
    }
    check(hr==S_FALSE&&isFeed&&!entries.empty());
    return entries;
}

Bytes fetch(){
    Net session=WinHttpOpen(L"HP5-Launcher/0.7.2",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0);
    WinHttpSetTimeouts(session,4500,4500,5500,7000);
    Net conn=WinHttpConnect(session,L"github.com",INTERNET_DEFAULT_HTTPS_PORT,0);
    auto path=L"/"s+repo+L"/releases.atom";
    Net req=WinHttpOpenRequest(conn,L"GET",path.c_str(),nullptr,nullptr,nullptr,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH);
    DWORD disabled=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
    check(WinHttpSetOption(req,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof disabled));
    check(WinHttpSendRequest(req,L"Accept: application/atom+xml\r\n",DWORD(-1),nullptr,0,0,0));
    check(WinHttpReceiveResponse(req,nullptr));
    DWORD code=0,n=sizeof code;
    check(WinHttpQueryHeaders(req,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&code,&n,nullptr)&&code==200);
    Bytes data;
    BYTE buf[16384];
    for(;;){
        check(WinHttpReadData(req,buf,sizeof buf,&n));
        if(!n)return data;
        check(data.size()+n<=maxFeed);
        data.insert(data.end(),buf,buf+n);
    }
}
List local(const Path& cache){
    try{
        const auto size=fs::file_size(cache);
        check(size>0&&size<=maxFeed);
        std::ifstream f(cache,std::ios::binary); Bytes data(static_cast<size_t>(size));
        readBytes(f,data.data(),data.size());
        auto saved=parse(data);
        if(!saved.empty()&&versionParts(saved.front().tag)>=launcherVersion)return saved;
    }catch(...){}
    return parse(resource(111));
}
void save(const Path& cache,const Bytes& data){
    // A read-only installation can still use the downloaded list in memory.
    std::error_code ec;
    fs::create_directories(cache.parent_path(),ec);
    if(ec)return;
    Path tmp=cache;
    tmp+=L"."+std::to_wstring(GetCurrentProcessId())+L".part";
    auto file=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return;
    DWORD written=0;
    bool ok=WriteFile(file,data.data(),DWORD(data.size()),&written,nullptr)&&written==data.size();
    CloseHandle(file);
    if(!ok||!MoveFileExW(tmp.c_str(),cache.c_str(),MOVEFILE_REPLACE_EXISTING))DeleteFileW(tmp.c_str());
}
} // namespace releases
