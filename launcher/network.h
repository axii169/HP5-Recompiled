#pragma once
#include <winhttp.h>
#pragma comment(lib,"winhttp.lib")
#include "channel.h"
struct Net{
    HINTERNET h;
    Net(HINTERNET v):h(v){if(!v)throw Str(L"Не удалось подключиться. Проверьте доступ к сети.");}
    Net(const Net&)=delete;
    ~Net(){WinHttpCloseHandle(h);}
    operator HINTERNET()const{return h;}
};
Str github(){return L"https://github.com/"s+repo;}
struct Transfer{
    const wchar_t* label;
    int start,finish;
};
Str request(Str url,const Path& file={},u64 bytes=0,Transfer progress={}){
    const auto fail=file.empty()?L"Не удалось проверить обновления. Проверьте соединение с GitHub.":L"Не удалось загрузить файл. Проверьте сеть и повторите попытку.";
    if(!url.starts_with(L"https://"))throw Str(L"Нужен адрес HTTPS.");
    auto slash=url.find(L'/',8);
    auto host=url.substr(8,slash-8);
    Net session=WinHttpOpen(L"HP5-Launcher/0.7.2",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0);
    WinHttpSetTimeouts(session,10000,12000,30000,30000);
    Net conn=WinHttpConnect(session,host.c_str(),443,0);
    Net req=WinHttpOpenRequest(conn,file.empty()?L"HEAD":L"GET",url.substr(slash).c_str(),nullptr,nullptr,nullptr,WINHTTP_FLAG_SECURE);
    DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    check(WinHttpSetOption(req,WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof policy));
    DWORD disabled=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    check(WinHttpSetOption(req,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof disabled));
    auto networkError=[&]{
        DWORD error=GetLastError();
        if(installLog.is_open())installLog<<"WinHTTP error "<<error<<std::endl;
        return Str(fail);
    };
    if(!WinHttpSendRequest(req,nullptr,0,nullptr,0,0,0)||!WinHttpReceiveResponse(req,nullptr))throw networkError();
    DWORD code=0,len=sizeof code;
    if(!WinHttpQueryHeaders(req,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&code,&len,nullptr))throw networkError();
    if(installLog.is_open())installLog<<"HTTP "<<code<<std::endl;
    if(code==404||code==403){
        if(file.empty())throw Str(L"Релиз недоступен. Возможно, репозиторий закрыт или версия ещё не опубликована.");
        throw L"Пакет "s+file.stem().wstring()+L" недоступен на сервере. Проверьте доступ к релизу или положите пакет рядом с лаунчером.";
    }
    if(code!=200)
        throw L"Сервер вернул код "s+std::to_wstring(code)+L". Проверьте публикацию релиза.";
    if(file.empty()){
        wchar_t finalUrl[4096]{};len=sizeof finalUrl;
        check(WinHttpQueryOption(req,WINHTTP_OPTION_URL,finalUrl,&len));return finalUrl;
    }
    std::ofstream out(file,std::ios::binary);
    check(bytes>0 && progress.label && bool(out));
    Bytes buffer(1<<17);u64 total=0;int last=-1;
    for(;;){
        DWORD n=0;if(!WinHttpReadData(req,buffer.data(),DWORD(buffer.size()),&n))throw networkError();
        if(!n)break;
        total+=n;check(total<=bytes);writeBytes(out,buffer.data(),n);
        int percent=int(total*100/bytes);
        if(last!=percent){
            report(progress.start+(progress.finish-progress.start)*percent/100,
                Str(progress.label)+L"  ·  "+std::to_wstring(total/1000000)+L" / "+std::to_wstring(bytes/1000000)+L" МБ");
            last=percent;
        }
    }
    out.close();
    if(installLog.is_open())installLog<<"Received "<<total<<" / "<<bytes<<", written: "<<bool(out)<<std::endl;
    if(total!=bytes||!out)throw Str(fail);return {};
}
std::array<unsigned,3> versionParts(Str tag){
    if(tag.starts_with(L"v"))tag.erase(0,1);
    std::array<unsigned,3> parts{};
    size_t i=0;
    const Str invalid=L"Неверный формат версии на GitHub.";
    for(int k=0;k<3;++k){
        if(k&&tag[i++]!=L'.')throw invalid;
        size_t first=i;
        while(tag[i]>=L'0'&&tag[i]<=L'9'){
            if(i-first>=6)throw invalid;
            parts[k]=parts[k]*10+tag[i++]-L'0';
        }
        if(first==i)throw invalid;
    }
    if(i!=tag.size()&&tag.substr(i)!=L"-beta")throw invalid;
    return parts;
}
Str newer(Str tag){
    auto parts=versionParts(tag);
    if(tag.starts_with(L"v"))tag.erase(0,1);
    return parts>launcherVersion?tag:Str{};
}
Str releaseVersion(const Str& url){
    Str prefix=github()+L"/releases/tag/";
    if(!url.starts_with(prefix))throw Str(L"На GitHub ещё нет опубликованной версии.");
    return newer(url.substr(prefix.size()));
}
Str latest(){
    if(!*repo)throw Str(L"Локальная сборка. Репозиторий GitHub пока не указан.");
    return releaseVersion(request(github()+L"/releases/latest"));
}
Str packageURL(Package p){
    Str base=mirror;
    if(base.empty()&&*repo)base=github()+L"/releases/download/"+packageTag+L"/";
    if(base.empty())throw L"Не найден "s+p.name+L". Положите пакет рядом с лаунчером.";
    return base+p.name;
}
using Downloader=void(*)(const Str&,const Path&,u64,Transfer);
void download(const Str& url,const Path& dest,u64 bytes,Transfer progress){
    request(url,dest,bytes,progress);
}
Path package(Package p,Transfer progress,Downloader fetch=download){
    Path file=root/p.name;
    if(installLog.is_open())installLog<<"Package "<<file.filename().string()<<std::endl;
    auto valid=[&](const Path& f){return fs::is_regular_file(f)&&fs::file_size(f)==p.bytes&&checksum(f)==p.sha;};
    report(progress.start,L"Проверка  ·  "s+progress.label);
    // Files supplied for offline use belong to the user. Never replace or delete them.
    if(valid(file)){
        if(installLog.is_open())installLog<<"Local SHA-256 OK"<<std::endl;
        return file;
    }
    report(progress.start,L"Загрузка  ·  "s+progress.label);
    Path temp=stage/(Str(p.name)+L".part");
    fetch(packageURL(p),temp,p.bytes,progress);
    report(progress.finish,L"Проверка SHA-256  ·  "s+progress.label);
    bool verifiedDownload=valid(temp);
    if(installLog.is_open())installLog<<"Download SHA-256 "<<(verifiedDownload?"OK":"FAILED")<<std::endl;
    if(!verifiedDownload)throw L"Загруженный пакет "s+p.name+L" не прошёл проверку SHA-256.";
    auto verified=stage/p.name;
    fs::rename(temp,verified);return verified;
}
