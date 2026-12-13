#pragma once
#include "ConnectedSurfaceAtlas.h"
namespace BoxImpostor::ConnectedColorPacking
{
struct Rect {unsigned x=0,y=0,w=0,h=0,dx=0,dy=0;};
struct Result {unsigned width=0,height=0;std::array<Rect,14> rects{};std::vector<uint8_t> pixels;bool packed=false;};
inline Result Pack(unsigned n,const uint8_t* color)
{
    Result r;const unsigned pitch=n+4,originalWidth=7*pitch,originalHeight=2*pitch;
    for(unsigned v=0;v<14;++v)
    {
        unsigned l=pitch,t=pitch,h=0,b=0;bool found=false;
        for(unsigned y=0;y<pitch;++y)for(unsigned x=0;x<pitch;++x)
            if(color[(size_t(v/7*pitch+y)*originalWidth+v%7*pitch+x)*4+3])
            {found=true;l=std::min(l,x);t=std::min(t,y);h=std::max(h,x);b=std::max(b,y);}
        if(!found){r.rects[v]={0,0,1,1,0,0};continue;}
        l=l>2?l-2:0;t=t>2?t-2:0;h=std::min(pitch-1,h+2);b=std::min(pitch-1,b+2);
        r.rects[v]={l,t,h-l+1,b-t+1,0,0};
    }
    std::array<unsigned,14> order{};std::iota(order.begin(),order.end(),0u);
    std::sort(order.begin(),order.end(),[&](unsigned a,unsigned b){return r.rects[a].h>r.rects[b].h;});
    size_t best=size_t(originalWidth)*originalHeight;auto chosen=r.rects;
    // Preserve integer coordinates exactly in half precision (up to 2048).
    for(unsigned w=64;w<=2048;w+=4)
    {
        auto trial=r.rects;unsigned x=0,y=0,row=0;bool ok=true;
        for(unsigned id:order){auto& a=trial[id];if(a.w>w){ok=false;break;}if(x+a.w>w){y+=row;x=row=0;}a.dx=x;a.dy=y;x+=a.w;row=std::max(row,a.h);}
        unsigned height=(y+row+3)&~3u;
        if(ok&&height<=2048&&size_t(w)*height<best){best=size_t(w)*height;r.width=w;r.height=height;chosen=trial;}
    }
    if(!r.width)return r;
    r.rects=chosen;r.pixels.resize(size_t(r.width)*r.height*4);r.packed=true;
    for(unsigned v=0;v<14;++v){const auto& a=r.rects[v];for(unsigned y=0;y<a.h;++y)
        std::memcpy(r.pixels.data()+(size_t(a.dy+y)*r.width+a.dx)*4,color+(size_t(v/7*pitch+a.y+y)*originalWidth+v%7*pitch+a.x)*4,a.w*4);}
    return r;
}
inline void Append(ConnectedSurfaceAtlas::Surface& s,const Result& r)
{
    if(!r.packed)return;const size_t base=2+3*(s.nodes.size()+s.vertices.size()+s.quads.size());
    s.height=unsigned((base+29+s.width-1)/s.width);s.texture.resize(size_t(s.width)*s.height*4);s.texture[1]=s.foliage?5:3;
    s.texture[base*4]=float(r.width);s.texture[base*4+1]=float(r.height);
    for(unsigned v=0;v<14;++v){const auto& a=r.rects[v];float* p=s.texture.data()+(base+1+2*v)*4;
        p[0]=float(a.x);p[1]=float(a.y);p[2]=float(a.w);p[3]=float(a.h);p[4]=float(a.dx);p[5]=float(a.dy);}
}
}
