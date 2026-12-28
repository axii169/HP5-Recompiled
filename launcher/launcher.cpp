#include "common.h"
#include "install.h"
#include "release_history.h"
#include "art.h"
#include <shobjidl.h>
#include <shellapi.h>
#include <thread>
#include <memory>
#include <windowsx.h>
#include "labels.h"
#include "history_panel.h"
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"uuid.lib")

using night::W;
using night::H;
constexpr wchar_t telegram[]=L"https://t.me/axii_stuff";
HWND window;
Path selection;
bool ready=false,busy=false,checking=false,pendingUpdate=false;
bool installingVoices=false,voiceDownload=false;
Str displayedVersion,status;
int progress=0,hover=0,focus=0,pressed=0;
std::unique_ptr<Bitmap> background;
bool backgroundSetup=false;
HistoryPanel panel;
constexpr UINT evt=WM_APP+10;
constexpr UINT_PTR feedTimer=1;
struct Message{int num;Str text;};
// The build log starts at 55%. Flush each earlier event too, in case
// the process disappears before the worker can report an error.
thread_local ULONGLONG installStart;
void beginInstallLog(const char* operation)noexcept{
    try{
        auto dir=root/".hp5-cache";
        fs::create_directories(dir);
        auto file=dir/"install.log";
        if((GetFileAttributesW(dir.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)||
           (fs::exists(file)&&(GetFileAttributesW(file.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)))return;
        installStart=GetTickCount64();
        installLog.open(file,std::ios::binary|std::ios::app);
        installLog<<"\nHP5 "<<gameVersion<<" "<<operation<<" "<<locale5::list[locale5::selected].code<<std::endl;
    }catch(...){}
}
void report(int number,Str text){
    if(installLog.is_open()){
        try{
            // Only fixed stage names and byte counts. No ISO or install paths.
            auto detail=number>=0?locale5::progressLabel(text,number,false):
                        number==-1||number==-6?L"OK"s:L"ERROR"s;
            auto utf8=Path(detail).u8string();
            installLog<<(GetTickCount64()-installStart)<<"ms "<<number<<" "<<reinterpret_cast<const char*>(utf8.c_str())<<std::endl;
        }catch(...){}
    }
    auto p=new Message{number,std::move(text)};
    if(!PostMessage(window,evt,0,(LPARAM)p))delete p;
}
void repaint(){InvalidateRect(window,nullptr,FALSE);}
Area area(int n){
    switch(n){
    case isoButton:return {43,297,183,44};
    case folderButton:return {238,297,183,44};
    case mainButton:return {68,ready?372:392,328,62};
    case otherButton:return {88,ready?448:467,288,45};
    case versionsButton:return {24,557,224,55};
    case languageButton:return {382,558,248,52};
    case contactButton:return {703,557,311,55};
    case minimizeButton:return {946,6,42,43};
    case exitButton:return {988,6,44,43};
    default:return {};
    }
}
bool active(int n){
    if(panel.open){
        if(n==closePanel||n==dismissPanel)return true;
        if(n==refreshPanel)return !panel.pending.valid();
        return n>=firstRelease&&n-firstRelease<int(panel.items.size());
    }
    switch(n){
    case minimizeButton:case exitButton:case versionsButton:case contactButton:return true;
    case isoButton:case folderButton:return !ready&&!busy&&!checking;
    case mainButton:return !busy&&!checking&&(ready||!selection.empty());
    case languageButton:
    case otherButton:return !busy&&!checking;
    default:return false;
    }
}
int hitAt(int x,int y){
    if(x<0||y<0||x>=W||y>=H)return none;
    if(panel.open)return panel.hit(x,y);
    for(int i=isoButton;i<=exitButton;i++)if(active(i)&&area(i).contains(x,y))return i;
    return none;
}
POINT logical(HWND h,LPARAM l,bool screen=false){
    RECT r{};GetClientRect(h,&r);
    POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
    if(screen)ScreenToClient(h,&p);
    return {MulDiv(p.x,W,std::max(1L,r.right)),MulDiv(p.y,H,std::max(1L,r.bottom))};
}
void setDrawQuality(Graphics& g){
    g.SetPageUnit(UnitPixel);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
}
void paint(Graphics& g){
    using namespace night;
    const bool setup=!ready&&!busy;
    if(!background||backgroundSetup!=setup){
        backgroundSetup=setup;
        background=std::make_unique<Bitmap>(W*2,H*2,PixelFormat32bppPARGB);
        Graphics b(background.get());setDrawQuality(b);b.ScaleTransform(2.f,2.f);
        Draw{b}.artwork(setup);
    }
    auto state=g.Save();
    g.ResetTransform();
    g.DrawImage(background.get(),0,0,2*W,2*H);
    g.Restore(state);
    Draw d{g};
    auto hot=[](int id){return !panel.open&&(hover==id||focus==id);};
    auto textCenter=[&](Str s,int y,float size,C color,const wchar_t* font=ui){
        d.txt(s,232,y,size,color,font,1);
    };
    if(hot(exitButton))d.rr(991,10,36,34,5,c(0x913d3d));
    if(hot(minimizeButton))d.rr(950,10,36,34,5,alpha(type,30));
    d.controls(c(0xf3eee2));
    if(busy){
        textCenter(installingVoices?L"Установка озвучки":pendingUpdate?labels::updating():labels::installing(),334,24,type,ser);
        float size=16;
        while(size>12&&d.width(status,size,mid)>426)size-=.5f;
        textCenter(status,382,size,cool,mid);
        d.rr(53,421,306,6,3,alpha(cool,58));
        float amount=std::clamp(progress,0,100)*3.06f;
        if(amount>0){d.box(53,421,amount,6,gold);d.dia(53+amount,424,6,gold);}
        d.txt(std::to_wstring(progress)+L" %",415,423,18,gold,mid,2);
        textCenter(labels::keepOpen(),474,15,cool);
    }else{
        if(setup){
            textCenter(labels::chooseSource(),255,16.3f,type,mid);
            textCenter(labels::languages(),278,13.6f,cool);
            for(int i:{isoButton,folderButton}){
                auto a=area(i);float x=float(a.x);
                C stroke=hot(i)?type:gold;
                d.rr(x,a.y,a.w,a.h,4,hot(i)?c(0x254058):c(0x102131,230));
                d.rr(x,a.y,a.w,a.h,4,stroke,.95f);
                if(i==isoButton){
                    d.ring(x+28,319,9,stroke,1.4f);d.ring(x+28,319,2,stroke,1.35f);
                    d.line(x+31,316,x+33,314,stroke);d.line(x+25,322,x+23,324,stroke);
                }else{
                    d.stroke({{x+17,326},{x+17,312},{x+25,312},{x+28,315},{x+36,315},{x+36,326},{x+17,326}},stroke,1.5f);
                    d.line(x+17,318,x+36,318,stroke,1.3f);
                }
                d.txt(i==isoButton?labels::chooseIso():labels::chooseFolder(),x+48,318,16,type,mid);
            }
            if(selection.empty())textCenter(labels::dropHere(),365,14.6f,cool);
            else{
                Str name=selection.filename().wstring();
                if(name.empty())name=selection.wstring();
                if(name.size()>96)name=name.substr(0,67)+L"…"+name.substr(name.size()-22);
                while(name.size()>12&&d.width(name,14.5f)>350)name.replace(name.size()/2-2,5,L"…");
                d.tick(218-d.width(name,14.5f)/2,366,c(0x9bdbc9));
                d.txt(name,245,365,14.5f,cool,ui,1);
            }
        }else if(pendingUpdate){
            textCenter(labels::available()+Path(gameVersion).wstring(),326,21,gold,ser);
            textCenter(labels::keepSaves(),352,14.5f,cool);
        }else{
            Str label=labels::installedVersion()+displayedVersion;
            if(label.size()>36)label=labels::installed();
            auto x=245-d.width(label,16.5f)*.5f;
            d.tick(x-18,337,c(0x9bdbc9));d.txt(label,x,336,16.5f,cool);
        }
        d.button(float(area(mainButton).y),pendingUpdate?labels::update():voiceDownload?L"Загрузить озвучку":ready?labels::play():labels::install(),
                 ready&&!pendingUpdate&&!voiceDownload,active(mainButton)||(panel.open&&(ready||!selection.empty())),hot(mainButton));
        Str label=checking?labels::checking():pendingUpdate?labels::skipUpdate():labels::checkUpdate();
        auto x=245-d.width(label,16,mid)*.5f;
        int y=ready?469:488;
        C color=hot(otherButton)?gold:cool;
        if(pendingUpdate)d.triangle(x-18,y+1,color,.7f);
        else d.refresh(x-19,y+1,color);
        d.txt(label,x,y,16,color,mid);
    }
    d.clock(51,584,gold);d.txt(labels::history(),73,583,17,hot(versionsButton)?gold:type,mid);
    const auto langColor=hot(languageButton)?gold:type;
    if(hot(languageButton))d.rr(382,562,248,44,5,alpha(gold,20));
    d.txt(labels::language(),480,583,15,cool,ui,2);
    d.line(495,574,495,594,alpha(gold,125),1);
    d.txt(locale5::list[locale5::selected].name,511,583,16.5f,langColor,mid);
    d.chevron(604,584,busy?cool:gold);
    d.arrow(226,585,gold);
    d.tg(731,584,gold);d.txt(labels::feedback(),754,583,16.5f,hot(contactButton)?gold:type,mid);
    d.arrow(992,584,gold,true);
    if(panel.open)panel.draw(d,hover,focus);
    else if(active(focus)){auto a=area(focus);d.rr(a.x-3,a.y-3,a.w+6,a.h+6,4,gold,1.25f);}
}

// Match the approved 2x mockup at all monitor scales. Cache the slow image decoding and static artwork.
void render(Graphics& target,int w,int h){
    Bitmap layer(W*2,H*2,PixelFormat32bppPARGB);
    {Graphics g(&layer);setDrawQuality(g);g.ScaleTransform(2.f,2.f);paint(g);}
    target.SetPageUnit(UnitPixel);
    target.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    target.SetPixelOffsetMode(PixelOffsetModeHalf);
    ImageAttributes edge;edge.SetWrapMode(WrapModeTileFlipXY);
    target.DrawImage(&layer,Rect(0,0,w,h),0,0,W*2,H*2,UnitPixel,&edge);
}
void info(Str s,bool error=false){MessageBoxW(window,locale5::message(s).c_str(),L"HP5 Recompiled",MB_OK|(error?MB_ICONWARNING:MB_ICONINFORMATION));}
void choose(bool folder){
    IFileOpenDialog* dlg=nullptr;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dlg))))return;
    FILEOPENDIALOGOPTIONS flags;dlg->GetOptions(&flags);
    dlg->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_DONTADDTORECENT|(folder?FOS_PICKFOLDERS:FOS_FILEMUSTEXIST));
    COMDLG_FILTERSPEC types[]={{L"Xbox 360 ISO",L"*.iso;*.xiso"}};
    if(!folder)dlg->SetFileTypes(1,types);
    dlg->SetTitle(folder?labels::folderTitle():labels::isoTitle());
    if(SUCCEEDED(dlg->Show(window))){
        IShellItem* item=nullptr;
        if(SUCCEEDED(dlg->GetResult(&item))){
            PWSTR path=nullptr;
            if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){selection=path;CoTaskMemFree(path);}
            item->Release();
        }
    }
    dlg->Release();repaint();
}
void startUpgrade(bool rebuild){
    busy=true;progress=0;status=labels::preparingUpdate();repaint();
    std::thread([rebuild]{
        try{upgrade(rebuild);report(-1,L"");}
        catch(const RebuildNeeded&){report(-5,L"");}
        catch(Str e){report(-2,e);}
        catch(...){report(-2,L"Не удалось обновить игру. Проверьте доступ к папке и свободное место.");}
    }).detach();
}
void togglePanel(bool show){
    focus=hover=pressed=0;
    if(show){
        panel.show();
        if(panel.pending.valid())SetTimer(window,feedTimer,100,nullptr);
    }else panel.open=false;
    repaint();
}
void startInstall(bool voices)try{
    busy=true;installingVoices=voices;progress=0;status=labels::preparingFiles();repaint();
    std::thread([path=selection,voices]{
        beginInstallLog(voices?"voice":"install");
        try{
            if(voices)addVoices();else install(path);
            report(voices?-6:-1,L"");
        }
        catch(Str e){report(-2,e);}
        catch(const std::system_error& e){
            if(installLog.is_open())installLog<<"System error "<<e.code().value()<<std::endl;
            report(-2,L"Проверьте доступ к папке, свободное место и целостность пакетов.");
        }
        catch(const std::exception&){report(-2,L"Проверьте доступ к папке, свободное место и целостность пакетов.");}
        catch(...){report(-2,L"Не удалось установить игру.");}
    }).detach();
}catch(...){
    busy=installingVoices=false;
    info(L"Не удалось установить игру.",true);repaint();
}
void chooseLanguage(){
    HMENU popup=CreatePopupMenu();
    if(!popup)return;
    for(int i=0;i<int(std::size(locale5::list));++i)
        AppendMenuW(popup,MF_STRING|(i==locale5::selected?MF_CHECKED:0),i+1,locale5::list[i].name);
    RECT box{};GetClientRect(window,&box);
    auto a=area(languageButton);
    POINT at{MulDiv(a.x+a.w/2,box.right,W),MulDiv(a.y,box.bottom,H)};
    ClientToScreen(window,&at);
    int choice=TrackPopupMenu(popup,TPM_RETURNCMD|TPM_NONOTIFY|TPM_BOTTOMALIGN|TPM_CENTERALIGN,
                              at.x,at.y,0,window,nullptr);
    DestroyMenu(popup);
    if(choice){
        try{
            locale5::save(root,ready,choice-1);
            voiceDownload=ready&&needsVoices(root/"Game");
            if(voiceDownload&&!pendingUpdate)startInstall(true);
        }
        catch(...){info(labels::saveError(),true);}
    }
    hover=focus=0;repaint();
}
void action(int n){
    if(!active(n))return;
    if(panel.open){
        if(n==dismissPanel||n==closePanel){togglePanel(false);return;}
        if(n==refreshPanel){
            panel.refresh(true);
            if(panel.pending.valid())SetTimer(window,feedTimer,100,nullptr);
        }else if(n>=firstRelease)panel.choose(n-firstRelease);
        hover=0;repaint();return;
    }
    switch(n){
    case minimizeButton:ShowWindow(window,SW_MINIMIZE);return;
    case exitButton:SendMessage(window,WM_CLOSE,0,0);return;
    case languageButton:chooseLanguage();return;
    case versionsButton:togglePanel(true);return;
    case contactButton:
        if((INT_PTR)ShellExecuteW(window,L"open",telegram,nullptr,nullptr,SW_SHOWNORMAL)<=32)
            info(L"Не удалось открыть Telegram.\nhttps://t.me/axii_stuff",true);
        return;
    case isoButton:case folderButton:choose(n==folderButton);return;
    }
    if(pendingUpdate&&n==mainButton){startUpgrade(false);return;}
    if(n==otherButton&&!pendingUpdate){
        checking=true;repaint();
        std::thread([]{try{report(-3,latest());}catch(Str s){report(-4,s);}catch(...){report(-4,L"Не удалось проверить обновления.");}}).detach();return;
    }
    if(ready){
        auto dir=root/"Game";
        if(voiceDownload){startInstall(true);return;}
        try{
            if(fs::is_regular_file(dir/"english-audio-only")&&locale5::Config(locale5::preference(root,true)).voice==1)
                info(labels::missingVoices());
        }catch(...){}
        if((INT_PTR)ShellExecuteW(window,L"open",(dir/L"hp5.exe").c_str(),nullptr,dir.c_str(),SW_SHOWNORMAL)<=32)
            info(labels::launchError(),true);
        else DestroyWindow(window);
        return;
    }
    startInstall(false);
}

void tab(bool reverse){
    const int count=panel.open?firstRelease+int(panel.items.size()):exitButton+1;
    hover=0;
    for(int i=0;i<count;++i){
        focus=(focus+(reverse?count-1:1))%count;
        if(focus!=dismissPanel&&active(focus))break;
    }
    if(panel.open&&focus>=firstRelease)panel.reveal(focus-firstRelease);
    repaint();
}
void onKey(WPARAM key,LPARAM flags){
    if(panel.open){
        switch(key){
        case VK_ESCAPE:togglePanel(false);return;
        case VK_UP:panel.move(-42);break;
        case VK_DOWN:panel.move(42);break;
        case VK_PRIOR:panel.move(-panel.view+60);break;
        case VK_NEXT:panel.move(panel.view-60);break;
        case VK_HOME:panel.move(-panel.maxScroll);break;
        case VK_END:panel.move(panel.maxScroll);break;
        case VK_F5:action(refreshPanel);return;
        default:break;
        }
        if(key==VK_UP||key==VK_DOWN||(key>=VK_PRIOR&&key<=VK_HOME)){
            hover=focus=0;repaint();return;
        }
    }
    if(key==VK_TAB){tab(GetKeyState(VK_SHIFT)<0);return;}
    if((key==VK_RETURN||key==VK_SPACE)&&!(flags&(1LL<<30))){
        if(focus)action(focus);
        else if(!panel.open)action(active(mainButton)?mainButton:isoButton);
    }
}
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
    switch(m){
    case WM_PAINT:{
        PAINTSTRUCT p;HDC dc=BeginPaint(h,&p);RECT r;GetClientRect(h,&r);
        if(r.right&&r.bottom){Graphics screen(dc);render(screen,r.right,r.bottom);}
        EndPaint(h,&p);return 0;}
    case WM_ERASEBKGND:return 1;
    case WM_NCHITTEST:{
        auto p=logical(h,l,true);
        if(!panel.open&&p.y>=0&&p.y<57&&p.x>=0&&p.x<945)return HTCAPTION;
        return HTCLIENT;}
    case WM_NCLBUTTONDBLCLK:return 0;
    case WM_MOUSEMOVE:{
        auto p=logical(h,l);
        if(pressed==scrollThumb){panel.drag(p.y);repaint();return 0;}
        int n=hitAt(p.x,p.y);
        if(hover!=n){hover=n;focus=0;repaint();}
        TRACKMOUSEEVENT track{sizeof track,TME_LEAVE,h};TrackMouseEvent(&track);
        SetCursor(LoadCursor(nullptr,n&&n!=dismissPanel?IDC_HAND:IDC_ARROW));return 0;}
    case WM_MOUSELEAVE:hover=0;repaint();return 0;
    case WM_LBUTTONDOWN:{
        auto p=logical(h,l);
        pressed=hitAt(p.x,p.y);focus=0;
        if(pressed==scrollThumb)panel.thumbGrab=p.y-panel.thumb().y;
        if(pressed)SetCapture(h);
        return 0;}
    case WM_CAPTURECHANGED:pressed=0;return 0;
    case WM_LBUTTONUP:{
        auto p=logical(h,l);
        int n=pressed;pressed=0;
        if(GetCapture()==h)ReleaseCapture();
        if(n&&n==hitAt(p.x,p.y))action(n);
        return 0;}
    case WM_MOUSEWHEEL:
        if(panel.open){
            panel.move(-MulDiv(GET_WHEEL_DELTA_WPARAM(w),66,WHEEL_DELTA));
            focus=hover=0;repaint();
        }
        return 0;
    case WM_KEYDOWN:onKey(w,l);return 0;
    case WM_TIMER:
        if(w==feedTimer&&panel.complete()){
            KillTimer(h,feedTimer);
            if(panel.open){focus=pressed=hover=0;repaint();}
        }
        return 0;
    case WM_DROPFILES:{
        HDROP drop=(HDROP)w;wchar_t file[32768];
        if(!busy&&!ready&&!panel.open&&DragQueryFileW(drop,0,file,32768)){selection=file;repaint();}
        DragFinish(drop);return 0;}
    case evt:{
        std::unique_ptr<Message> msg((Message*)l);
        if(msg->num>=0){progress=msg->num;status=locale5::progressLabel(msg->text,progress,pendingUpdate);}
        else if(msg->num==-1){busy=false;ready=true;pendingUpdate=false;displayedVersion=Path(gameVersion).wstring();focus=0;}
        else if(msg->num==-6){
            busy=installingVoices=voiceDownload=false;focus=0;
            info(L"Русская озвучка установлена. Выбрать её можно в настройках игры.");
        }
        else if(msg->num==-5){
            busy=false;
            if(MessageBoxW(h,labels::rebuildQuestion(),
                           L"HP5 Recompiled",MB_YESNO|MB_DEFBUTTON2)==IDYES)startUpgrade(true);
        }
        else if(msg->num==-2){
            busy=false;
            if(installingVoices){
                // An interrupted optional download must not block offline play.
                installingVoices=voiceDownload=false;
                msg->text+=L"\n\nДля повтора снова выберите Русский в лаунчере.";
            }
            info(msg->text,true);
        }
        else{
            checking=false;
            if(msg->num==-4)info(msg->text);
            else if(msg->text.empty())info(labels::current());
            else if(MessageBoxW(h,(labels::version()+msg->text+labels::releaseQuestion()).c_str(),L"HP5 Recompiled",MB_YESNO)==IDYES)
                ShellExecuteW(h,L"open",(github()+L"/releases/latest").c_str(),nullptr,nullptr,SW_SHOW);
        }
        repaint();return 0;}
    case WM_CLOSE:
        if(busy){info(labels::wait());return 0;}
        DestroyWindow(h);return 0;
    case WM_DESTROY:KillTimer(h,feedTimer);PostQuitMessage(0);return 0;
    }
    return DefWindowProc(h,m,w,l);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    // Old standalone downloads have no offline build kit. Never enter their
    // update, repair, language download or GUI flow under RecompLauncher.
    wchar_t managed[2]{};
    if(GetEnvironmentVariableW(L"RECOMPLAUNCHER",managed,2)==1&&managed[0]==L'1'){
        constexpr char msg[]="Use the portable HP5 Recompiled ZIP for RecompLauncher.\n";
        DWORD written;WriteFile(GetStdHandle(STD_ERROR_HANDLE),msg,sizeof(msg)-1,&written,nullptr);
        return 2;
    }
    wchar_t file[32768];GetModuleFileNameW(nullptr,file,32768);root=Path(file).parent_path();
    Handle lock{CreateMutexW(nullptr,TRUE,L"Local\\HP5RecompiledSetup")};
    if(GetLastError()==ERROR_ALREADY_EXISTS)return 1;
    SetProcessDPIAware();CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    ULONG_PTR gdip;GdiplusStartupInput input;GdiplusStartup(&gdip,&input,nullptr);
    try{
        ready=fs::is_regular_file(root/"Game/hp5.exe")&&fs::is_regular_file(root/"Game/build.version");
        locale5::load(root,ready);
        if(ready){
            auto version=installedVersion(root/"Game");
            pendingUpdate=version==previous071||version==previous070||version==previousVersion;
            voiceDownload=needsVoices(root/"Game");
            displayedVersion=version.empty()?L"—":Path(version).wstring();
        }else selection=detect();
    }catch(...){}
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=proc;cls.hIcon=LoadIcon(instance,MAKEINTRESOURCE(101));cls.lpszClassName=L"HP5Launcher";cls.hCursor=LoadCursor(nullptr,IDC_ARROW);
    RegisterClassW(&cls);
    DWORD style=WS_POPUP|WS_SYSMENU|WS_MINIMIZEBOX;
    RECT work;SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    double scale=std::min({GetDpiForSystem()/96.,(work.right-work.left-32.)/W,(work.bottom-work.top-28.)/H});
    RECT rect{0,0,LONG(W*scale),LONG(H*scale)};AdjustWindowRect(&rect,style,FALSE);
    auto width=rect.right-rect.left,height=rect.bottom-rect.top;
    window=CreateWindowExW(WS_EX_ACCEPTFILES,cls.lpszClassName,L"Harry Potter and the Order of the Phoenix   ·   Recompiled",style,
        (work.left+work.right-width)/2,(work.top+work.bottom-height)/2,width,height,nullptr,nullptr,instance,nullptr);
    if(!window)return 2;
    ShowWindow(window,show);MSG msg;
    while(GetMessage(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessage(&msg);}
    background.reset();GdiplusShutdown(gdip);CoUninitialize();return 0;
}
