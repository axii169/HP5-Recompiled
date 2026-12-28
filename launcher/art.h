#pragma once
#include <gdiplus.h>
#include <cmath>
#pragma comment(lib,"gdiplus.lib")
using namespace Gdiplus;
namespace night {
using std::vector;
using std::initializer_list;
using S=Str;
using P=PointF;
using R=RectF;
using C=Color;
const wchar_t *ui=L"Segoe UI",*mid=L"Segoe UI Semibold",*ser=L"Georgia",*rom=L"Times New Roman";
C c(unsigned n,int a=255){return C(a,n>>16,n>>8,n);}
C alpha(C v,int a){return C(a,v.GetR(),v.GetG(),v.GetB());}
constexpr int W=1040,H=620;

const C sky=c(0x050d17),gold=c(0xe3c385),type=c(0xf6edda),cool=c(0xd2dce6);
struct Draw{
 Graphics& g;
 void box(float x,float y,float w,float h,C a){SolidBrush b(a);g.FillRectangle(&b,x,y,w,h);}
 void line(float x,float y,float xx,float yy,C a,float sz=1){Pen p(a,sz);p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);g.DrawLine(&p,x,y,xx,yy);}
 void stroke(initializer_list<P> pts,C a,float sz=1){Pen p(a,sz);p.SetLineJoin(LineJoinRound);p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);g.DrawLines(&p,pts.begin(),int(pts.size()));}
 void poly(initializer_list<P> pts,C a){SolidBrush b(a);g.FillPolygon(&b,pts.begin(),int(pts.size()));}
 void frame(float x,float y,float w,float h,C a,float sz=1){Pen p(a,sz);g.DrawRectangle(&p,x,y,w,h);}
 void rr(float x,float y,float w,float h,float r,C a,float sz=0){
    GraphicsPath path;float d=r*2;path.AddArc(x,y,d,d,180,90);path.AddArc(x+w-d,y,d,d,270,90);path.AddArc(x+w-d,y+h-d,d,d,0,90);path.AddArc(x,y+h-d,d,d,90,90);path.CloseFigure();
    if(sz==0){SolidBrush b(a);g.FillPath(&b,&path);}else{Pen pen(a,sz);g.DrawPath(&pen,&path);}
 }
 void dot(float x,float y,float r,C a){SolidBrush b(a);g.FillEllipse(&b,x-r,y-r,2*r,2*r);}
 void ring(float x,float y,float r,C a,float t=1){Pen p(a,t);g.DrawEllipse(&p,x-r,y-r,2*r,2*r);}
 void dia(float x,float y,float r,C a){poly({{x,y-r},{x+r,y},{x,y+r},{x-r,y}},a);}
 void grad(float x,float y,float w,float h,C a,C b,bool horiz=false){
    LinearGradientBrush f(P(x-.1f,y-.1f),horiz?P(x+w+.1f,y-.1f):P(x-.1f,y+h+.1f),a,b);
    g.FillRectangle(&f,x,y,w,h);
 }

 void photo(int id,float x,float y,float w,float h){
    const auto data=releases::resource(id);
    auto stream=releases::stream(data.data(),data.size());
    Bitmap im(stream.Get());
    if(im.GetLastStatus()!=Ok)return;
    float iw=float(im.GetWidth()),ih=float(im.GetHeight()),scale=std::max(w/iw,h/ih);
    ImageAttributes attrs;attrs.SetWrapMode(WrapModeTileFlipXY);
    g.DrawImage(&im,R(x,y,w,h),(iw-w/scale)*.5f,0.f,w/scale,h/scale,UnitPixel,&attrs);
 }
 float width(S text,float size,const wchar_t*family=ui,int st=0){
    Gdiplus::Font font(family,size,st,UnitPixel);R r;
    g.MeasureString(text.c_str(),-1,&font,P(0,0),StringFormat::GenericTypographic(),&r);return r.Width;
 }
 void txt(S text,float x,float y,float size,C color,const wchar_t* family=ui,int align=0,int st=0,float track=0){
    SolidBrush b(color);Gdiplus::Font font(family,size,st,UnitPixel);
    StringFormat fmt(StringFormat::GenericTypographic());fmt.SetLineAlignment(StringAlignmentCenter);fmt.SetFormatFlags(fmt.GetFormatFlags()|StringFormatFlagsNoWrap|StringFormatFlagsMeasureTrailingSpaces);
    if(!track){fmt.SetAlignment(StringAlignment(align));g.DrawString(text.c_str(),-1,&font,P(x,y),&fmt,&b);return;}
    vector<float> len;float total=-track;
    for(auto ch:text){R r;g.MeasureString(&ch,1,&font,P(0,0),&fmt,&r);len.push_back(r.Width+track);total+=len.back();}
    if(align==1)x-=total*.5f;if(align==2)x-=total;
    for(unsigned i=0;i<text.size();i++){g.DrawString(&text[i],1,&font,P(x,y),&fmt,&b);x+=len[i];}
 }
 void star(float x,float y,float r,C a){
    poly({{x,y-r},{x+r*.20f,y-r*.19f},{x+r*.78f,y},{x+r*.20f,y+r*.19f},{x,y+r},{x-r*.20f,y+r*.19f},{x-r*.78f,y},{x-r*.20f,y-r*.19f}},a);
 }
 void rays(float x,float y,float span,C a){
    star(x,y,10,a);for(int d:{-1,1}){dia(x+d*15,y,2,a);line(x+d*23,y,x+d*span,y,alpha(a,135),.85f);}
 }
 void controls(C a){line(962,27,974,27,a,1.35f);line(1003,21,1015,33,a,1.35f);line(1015,21,1003,33,a,1.35f);}
 void triangle(float x,float y,C a,float z=1){poly({{x-5*z,y-8*z},{x+7*z,y},{x-5*z,y+8*z}},a);}
 void arrow(float x,float y,C a,bool diagonal=false){
    if(diagonal){line(x-5,y+5,x+5,y-5,a,1.55f);stroke({{x-4,y-5},{x+5,y-5},{x+5,y+4}},a,1.55f);}
    else{line(x-8,y,x+7,y,a,1.5f);stroke({{x+2,y-5},{x+7,y},{x+2,y+5}},a,1.5f);}
 }
 void chevron(float x,float y,C a,bool up=false){float d=up?-1:1;stroke({{x-5,y-2*d},{x,y+3*d},{x+5,y-2*d}},a,1.7f);}
 void refresh(float x,float y,C a){
    Pen p(a,1.65f);p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
    for(float d:{-1.f,1.f}){
        g.DrawArc(&p,x-7.6f,y-7.6f,15.2f,15.2f,d>0?188.f:8.f,146.f);
        stroke({{x+2.3f*d,y-2.8f*d},{x+7.6f*d,y-2.8f*d},{x+7.6f*d,y-8.1f*d}},a,1.65f);
    }
 }
 void clock(float x,float y,C a,float z=1){
    Pen p(a,1.6f);g.DrawArc(&p,x-9*z,y-9*z,18*z,18*z,196.f,307.f);
    stroke({{x-10*z,y-7*z},{x-9*z,y-1*z},{x-3*z,y-2*z}},a,1.65f);
    stroke({{x,y-5*z},{x,y},{x+3.5f*z,y+2.5f*z}},a,1.5f);
 }
 void tg(float x,float y,C a,float z=1){
    GraphicsState state=g.Save();g.TranslateTransform(x,y);g.ScaleTransform(z,z);
    GraphicsPath p;p.AddBezier(-10.f,-1.f,-7.f,-2.f,5.f,-7.5f,9.f,-9.f);p.AddBezier(9.f,-9.f,11.f,-9.8f,11.f,-8.f,10.8f,-7.f);
    p.AddLine(10.8f,-7.f,8.f,8.f);p.AddBezier(8.f,8.f,7.9f,9.3f,7.f,10.f,5.5f,9.f);
    p.AddLine(5.5f,9.f,-2.f,3.5f);p.AddLine(-2.f,3.5f,6.f,-4.8f);p.AddLine(6.f,-4.8f,-4.4f,1.9f);
    p.AddLine(-4.4f,1.9f,-10.f,.1f);p.AddBezier(-10.f,.1f,-11.f,-.1f,-11.f,-.7f,-10.f,-1.f);
    p.CloseFigure();SolidBrush b(a);g.FillPath(&b,&p);g.Restore(state);
 }
 void tick(float x,float y,C a){ring(x,y,8.5f,a,1.4f);stroke({{x-4,y},{x-1.3f,y+3},{x+4.3f,y-3}},a,1.8f);}
 void wings(float x,float y,float size,C a){
    auto state=g.Save();g.TranslateTransform(x,y);g.ScaleTransform(size,size);
    for(float d:{-1.f,1.f}){
       poly({{0,0},{d*8,-7},{d*25,-10},{d*21,-6},{d*10,-4},{d*3,1}},a);
       poly({{d*3,2},{d*11,-2},{d*19,-3.5f},{d*15,0},{d*10,.5f},{d*5,4}},a);
       poly({{d*5,5},{d*10,2},{d*14,2},{d*8,7}},a);
    }
    poly({{-2,0},{2,0},{0,12}},a);star(0,-8,5,a);g.Restore(state);
 }

 void artwork(bool setup){
    box(0,0,W,H,sky);
    // Top-align the film still. Keep the lake traffic below the viewport,
    // and leave space for the wordmark to the left of the great hall.
    constexpr float x=145, y=53, w=1130, h=474;
    photo(109,x,y,w,h);
    box(x,y,280-x,h,sky);
    grad(280,y,264,h,sky,alpha(sky,0),true);
    grad(140,y,445,h,alpha(sky,210),alpha(sky,0),true);
    grad(0,y,W,111,sky,alpha(sky,0));
    grad(0,y,W,54,alpha(sky,205),alpha(sky,0));
    grad(0,y+h-65,W,65,alpha(sky,0),sky);
    grad(0,y+h-16,W,16,alpha(sky,0),sky);
    box(0,550,W,70,sky);
    grad(920,0,120,550,alpha(sky,0),alpha(sky,132),true);
    wings(49,33,.72f,gold);
    txt(L"HP5 RECOMPILED",80,32,13,type,mid,0,0,2.05f);
    auto state=g.Save();
    if(setup)g.TranslateTransform(0,-39);
    photo(110,54,103,356,130);
    txt(L"AND THE ORDER OF THE PHOENIX",232,247,16.5f,type,rom,1,0,1.12f);
    if(!setup)rays(232,289,149,gold);
    g.Restore(state);

    line(34,550,1006,550,c(0xcfb681,118));dia(520,550,4.5f,gold);
 }
 void button(float y,Str label,bool play,bool enabled,bool hot){
    auto state=g.Save();g.TranslateTransform(0,y-372);
    auto btn=[&](float a,C fill,float pen){
        float x=68+a,y=372+a,w=328-2*a,h=62-2*a,q=8-a*.48f;
        P p[]={{x+q,y},{x+w-q,y},{x+w,y+q},{x+w,y+h-q},{x+w-q,y+h},{x+q,y+h},{x,y+h-q},{x,y+q}};
        if(!pen){LinearGradientBrush b(P(x,y-1),P(x,y+h+1),!enabled?c(0x66717c):hot?c(0xfff2cd):c(0xffe8b2),!enabled?c(0x3c4855):hot?c(0xeec587):c(0xd4a968));g.FillPolygon(&b,p,8);}
        else {Pen b(fill,pen);g.DrawPolygon(&b,p,8);}
    };
    btn(0,gold,0);btn(0,enabled?c(0xffecbb):c(0x84929d),1.2f);btn(4,enabled?c(0x875e28):c(0x414855),.85f);
    dia(88,403,2.8f,enabled?c(0x825722):c(0xa7b0b5));dia(376,403,2.8f,enabled?c(0x825722):c(0xa7b0b5));

    if(play)triangle(185,403,c(0x241e16),.95f);
    txt(label,play?244:232,401,play?26:23,enabled?c(0x211b14):c(0xe1e6eb),ser,1);
    g.Restore(state);
 }
};
} // namespace night
