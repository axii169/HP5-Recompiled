#include "launcher.cpp"
#include <cassert>

void capture(const wchar_t* name,int width=W,int height=H){
    CLSID png;CLSIDFromString(L"{557cf406-1a04-11d3-9a73-0000f81ef32e}",&png);
    Bitmap bmp(width,height,PixelFormat24bppRGB);
    {Graphics g(&bmp);render(g,width,height);}
    check(bmp.Save((root/name).c_str(),&png,nullptr)==Ok);
}

void testHistory(bool online){
    auto baseline=releases::resource(111);
    auto current=releases::parse(baseline);
    check(current.size()==3&&current.front().tag==L"v0.7.2"&&current.front().version==L"0.7.2 beta");
    check(current.front().notes.size()==3&&current[1].notes.size()==2&&current.back().tag==L"v0.7.0"&&current.back().notes.size()==6);
    std::string feed(baseline.begin(),baseline.end());
    auto first=feed.find("<entry>");
    auto xml=feed.substr(first,feed.find("</entry>")+8-first);
    auto add=[&](std::string ver){
        auto s=xml;
        for(size_t i=0;(i=s.find("v0.7.2",i))!=std::string::npos;i+=ver.size())s.replace(i,6,ver);
        feed.insert(first,s);
    };
    add("v0.6.6");add("packages-v0.7.0");add("v0.6.99");add("v0.7.0");
    check(releases::parse(Bytes(feed.begin(),feed.end())).size()==3);
    for(int i=1;i<=12;i++)add("v0.7."+std::to_string(i));
    auto list=releases::parse(Bytes(feed.begin(),feed.end()));
    check(list.size()==13&&list.front().version==L"0.7.12 beta");
    check(list.back().tag==L"v0.7.0");
    std::string bad="<!DOCTYPE feed [<!ENTITY a 'no'>]><feed>&a;</feed>";
    bool failed=false;
    try{releases::parse(Bytes(bad.begin(),bad.end()));}catch(...){failed=true;}
    check(failed);
    Path cache=root/"test-cache/releases.atom";
    releases::save(cache,Bytes{'x'});
    check(releases::local(cache)[0].tag==L"v0.7.2");
    releases::save(cache,Bytes(feed.begin(),feed.end()));
    check(releases::local(cache).size()==13);
    panel.items=current;panel.open=true;
    if(online){
        panel.refresh(true);
        check(panel.pending.valid()&&panel.pending.wait_for(std::chrono::seconds(30))==std::future_status::ready);
        check(panel.complete()&&!panel.offline,"Live feed unavailable");
        check(releases::local(panel.cache()).size()==panel.items.size());
        std::cout<<"Live GitHub releases: "<<panel.items.size()<<std::endl;
        for(auto& r:panel.items){
            check(versionParts(r.tag)>=releases::firstVersion);
            std::wcout<<r.tag<<L" ("<<r.notes.size()<<L" notes)"<<std::endl;
        }
    }
    capture(L"history.png");
    check(hitAt(983,48)==closePanel&&hitAt(768,129)==firstRelease&&hitAt(240,395)==dismissPanel);
    check(!active(mainButton)&&!active(contactButton));
    action(firstRelease);check(panel.selected==-1);
    action(firstRelease);check(panel.selected==0);
    panel.items=std::move(list);panel.measured=-2;
    capture(L"scroll.png");check(panel.maxScroll>0);
    onKey(VK_END,0);check(panel.scroll==panel.maxScroll);
    check(hitAt(859,590)==firstRelease+12);
    action(firstRelease+12);
    capture(L"scroll-end.png");check(panel.selected==12);
    panel.thumbGrab=0;panel.drag(panel.top);check(panel.scroll==0);
    onKey(VK_ESCAPE,0);check(!panel.open);
    check(hitAt(49,583)==versionsButton&&hitAt(732,589)==contactButton);
    check(Str(telegram)==L"https://t.me/axii_stuff");
}
int main(int argc,char** argv)try{
    root=fs::absolute("work/night");
    check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)));
    ULONG_PTR token;GdiplusStartupInput input;GdiplusStartup(&token,&input,nullptr);
    check(locale5::systemLanguage(0x0419)==1&&locale5::systemLanguage(0x0407)==0&&locale5::systemLanguage(0x0409)==0);
    check(hitAt(523,583)==languageButton);
    auto test=root/"lang-test";
    fs::create_directories(test/"Game/settings");
    auto config=locale5::preference(test,true);
    std::string existing="[ui]\r\nfullscreen = true\r\n[hp5]\r\nlanguage = 'ru'\r\nvoice_language = 'en' # keep\r\n";
    {std::ofstream out(config,std::ios::binary);out<<existing;}
    locale5::load(test,true);check(locale5::selected==1);
    for(int i=0;i<6;++i){
        locale5::save(test,false,i);
        locale5::load(test,false);check(locale5::selected==i);
        locale5::save(test,true,i);
        locale5::load(test,true);check(locale5::selected==i);
        auto expected=existing;
        expected.insert(expected.find("language ="),"text_language = '"s+locale5::list[i].code+"'\r\n");
        check(locale5::read(config)==expected);
        capture((L"setup-"s+std::to_wstring(i)+L".png").c_str());
    }
    locale5::selected=locale5::systemLanguage();
    capture(L"setup.png");
    check(hitAt(78,312)==isoButton&&hitAt(318,314)==folderButton&&!active(mainButton));
    selection=L"Harry Potter and the Order of the Phoenix (Europe) (En,Fr,De,Es,It).iso";
    capture(L"iso.png");check(active(mainButton)&&hitAt(280,430)==mainButton);
    busy=true;progress=65;status=L"Сборка игры  ·  скомпилировано модулей: 44";
    capture(L"build.png");check(!active(mainButton));
    busy=false;ready=true;pendingUpdate=true;displayedVersion=Path(previousVersion).wstring();
    capture(L"upgrade.png");
    pendingUpdate=false;displayedVersion=Path(gameVersion).wstring();
    capture(L"play.png");capture(L"dpi.png",1560,930);
    check(hitAt(184,405)==mainButton&&hitAt(195,466)==otherButton);
    check(hitAt(967,27)==minimizeButton&&hitAt(1008,27)==exitButton);
    for(int i=0;i<6;++i){
        locale5::selected=i;capture((L"play-"s+std::to_wstring(i)+L".png").c_str());
    }
    locale5::selected=locale5::systemLanguage();
    testHistory(argc>1&&std::string(argv[1])=="--online");
    background.reset();GdiplusShutdown(token);CoUninitialize();
    std::cout<<"Launcher screens, input, feed, cache and scrolling OK\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
catch(...){std::cerr<<"Preview error\n";return 1;}
