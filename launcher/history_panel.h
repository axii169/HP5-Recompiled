#pragma once
#include <future>

struct Area {
    int x,y,w,h;
    bool contains(int px,int py)const{return x<=px&&px<x+w&&y<=py&&py<y+h;}
};
enum Control {
    none,isoButton,folderButton,mainButton,otherButton,versionsButton,contactButton,languageButton,
    minimizeButton,exitButton,dismissPanel,closePanel,refreshPanel,scrollThumb,firstRelease
};

struct HistoryPanel {
    static constexpr int top=95,view=night::H-top,row=74;
    struct Note {Str text; int y; bool first;};
    bool open=false,offline=false;
    int selected=0,scroll=0,maxScroll=0,thumbGrab=0;
    int measured=-2,expansion=0;
    ULONGLONG lastFetch=0;
    releases::List items;
    std::vector<Note> lines;
    std::future<Bytes> pending;

    Path cache()const{return root/L".hp5-cache"/L"releases.atom";}
    void load(){
        if(!items.empty())return;
        try{items=releases::local(cache());}
        catch(...){offline=true;}
    }
    void refresh(bool force){
        if(pending.valid()||(!force&&lastFetch&&GetTickCount64()-lastFetch<300000))return;
        try{
            // A promise (unlike an async-launched future) doesn't join on UI teardown.
            std::promise<Bytes> job;
            pending=job.get_future();
            std::thread([job=std::move(job)]() mutable {
                try{job.set_value(releases::fetch());}catch(...){job.set_value({});}
            }).detach();
        }catch(...){pending={};offline=true;}
    }
    bool complete(){
        if(!pending.valid()||pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
        try{
            auto data=pending.get();
            auto fresh=releases::parse(data);
            Str saved=selected>=0&&selected<int(items.size())?items[selected].tag:Str{};
            bool followLatest=selected==0&&scroll==0;
            items=std::move(fresh);
            if(!followLatest&&!saved.empty()){
                auto it=std::find_if(items.begin(),items.end(),[&](auto& item){return item.tag==saved;});
                selected=it==items.end()?0:int(it-items.begin());
            }
            measured=-2;
            offline=false;lastFetch=GetTickCount64();
            releases::save(cache(),data);
        }catch(...){offline=true;lastFetch=0;}
        return true;
    }
    void show(){
        open=true;selected=scroll=0;load();refresh(false);
    }
    int rowY(int i)const{return top+row*i+(selected>=0&&i>selected?expansion:0)-scroll;}
    Area thumb()const{
        int h=std::max(34,view*view/(maxScroll+view));
        return {1020,top+scroll*(view-h)/std::max(1,maxScroll),16,h};
    }
    void move(int delta){scroll=std::clamp(scroll+delta,0,maxScroll);}
    void drag(int y){
        int travel=view-thumb().h;
        if(travel>0)scroll=int(std::clamp(y-top-thumbGrab,0,travel)*1LL*maxScroll/travel);
    }
    int hit(int x,int y)const{
        if(x<500)return dismissPanel;
        if(y<top){
            if(Area{966,24,48,49}.contains(x,y))return closePanel;
            if(Area{918,27,42,44}.contains(x,y)&&!pending.valid())return refreshPanel;
            return none;
        }
        if(maxScroll>0&&thumb().contains(x,y))return scrollThumb;
        for(int i=0;i<int(items.size());++i)
            if(Area{520,rowY(i),490,row}.contains(x,y))return firstRelease+i;
        return none;
    }
    void choose(int i){
        if(i<0||i>=int(items.size()))return;
        selected=i==selected?-1:i;measured=-2;
        scroll=std::max(0,i*row-(view-row)/2);
    }
    void reveal(int i){
        int y=rowY(i);
        if(y<top)move(y-top);
        if(y+row>night::H)move(y+row-night::H);
    }
    void measure(night::Draw& d){
        if(selected==measured)return;
        measured=selected;
        lines.clear();expansion=0;
        if(selected>=0&&selected<int(items.size())){
            // Wrap once per selected release, including long unbroken tokens.
            int y=15;
            for(const Str& s:items[selected].notes){
                size_t pos=0;
                while(pos<s.size()){
                    size_t low=1,high=std::min<size_t>(128,s.size()-pos);
                    while(low<high){
                        auto mid=(low+high+1)/2;
                        if(d.width(s.substr(pos,mid),16.2f)<=441)low=mid;else high=mid-1;
                    }
                    if(pos+low<s.size()){
                        auto at=s.rfind(L' ',pos+low);
                        if(at!=Str::npos&&at>pos)low=at-pos;
                    }
                    lines.push_back({s.substr(pos,low),y,pos==0});
                    pos+=low;while(pos<s.size()&&s[pos]==L' ')++pos;
                    y+=22;
                }
                y+=8;
            }
            expansion=y+10;
            if(selected==0&&items.size()==2)expansion=std::max(expansion,view-2*row);
        }
        maxScroll=std::max(0,int(items.size())*row+expansion-view);
        if(selected>=0&&selected*row+row+expansion-scroll>view)
            scroll=std::max(scroll,selected*row);
        move(0);
    }
    void draw(night::Draw& d,int hover,int focus){
        using namespace night;
        measure(d);
        d.box(0,0,W,H,alpha(sky,117));d.grad(410,0,90,H,alpha(sky,0),c(0x000610,175),true);
        d.box(500,0,540,H,c(0x091522));d.line(500,0,500,H,c(0xb99965),1.4f);
        d.txt(labels::history(),537,48,30,type,ser);
        if(offline||pending.valid())
            d.txt(pending.valid()?labels::loading():labels::cached(),906,49,13.5f,cool,ui,2);
        auto shade=[&](int id){return hover==id||focus==id?gold:type;};
        d.refresh(939,49,pending.valid()?alpha(cool,110):shade(refreshPanel));
        d.line(984,43,996,55,shade(closePanel),1.6f);d.line(996,43,984,55,shade(closePanel),1.6f);
        d.line(537,94,999,94,alpha(gold,117));d.dia(537,94,3,gold);
        auto saved=d.g.Save();
        d.g.SetClip(Rect(502,top,538,view));
        if(items.empty())d.txt(pending.valid()?labels::githubLoading():labels::noHistory(),537,154,17,cool);
        for(int i=0;i<int(items.size());++i){
            int y=rowY(i),id=firstRelease+i;
            const auto& item=items[i];
            if(y+row>=top&&y<H){
                if(hover==id||focus==id)d.rr(523,y+5,488,row-10,4,alpha(gold,20));
                if(i)d.line(537,y,999,y,alpha(gold,95));
                d.txt(item.version,537,y+36,22,i==selected?gold:shade(id),mid);
                d.txt(item.date,953,y+37,15,cool,ui,2);
                d.chevron(988,y+37,gold,i==selected);
            }
            if(i==selected){
                for(auto& ln:lines){
                    int baseline=y+row+ln.y;
                    if(baseline<top-12)continue;
                    if(baseline>H+12)break;
                    if(ln.first)d.dia(541,baseline+1,2.8f,gold);
                    d.txt(ln.text,558,baseline,16.2f,cool);
                }
            }
        }
        if(maxScroll){
            auto r=thumb();
            d.rr(1026,top+2,3,view-4,1.5f,alpha(cool,42));
            d.rr(1025,r.y+2,5,r.h-4,2.5f,hover==scrollThumb?gold:alpha(gold,170));
        }
        d.g.Restore(saved);
    }
};
