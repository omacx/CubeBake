#pragma once
#include "SixViewShell.h"
namespace BoxImpostor::SupplementalPatches
{
    constexpr unsigned Count=4;
    inline Shell::Point Direction(unsigned i)
    {
        constexpr float k=.57735026919f;
        static constexpr Shell::Point directions[]={{k,k,k},{-k,k,-k},{-k,-k,k},{k,-k,-k}};
        return directions[i%Count];
    }
    inline Shell::Point Right(unsigned i)
    {
        const auto d=Direction(i);return Shell::Unit({-d[1],d[0],0});
    }
    inline Shell::Point Up(unsigned i)
    {
        const auto r=Right(i),d=Direction(i);
        return {d[1]*r[2]-d[2]*r[1],d[2]*r[0]-d[0]*r[2],d[0]*r[1]-d[1]*r[0]};
    }
    struct Patch
    {
        unsigned view=0;
        std::array<float,4> atlas{},capture{},range{}; // pixel rect (interior), UV rect, axial min/max
        size_t samples=0;
    };
    struct Result { std::array<Patch,Count> patches{}; unsigned count=0,skipped=0; size_t novel=0; };
    // Extra images have no gutters and common-radius depth. Primary depth is
    // tightly encoded per axis. All source buffers are immutable until packing.
    inline Result Pack(unsigned size,uint8_t* color,uint8_t* normalDepth,
        const std::array<const uint8_t*,Count>& extraColor,const std::array<const uint8_t*,Count>& extraDepth,
        const Shell::Point& extents,float cutoff)
    {
        Result result;
        const unsigned pitch=size+4,width=3*pitch,height=2*pitch;
        const size_t pixels=size_t(width)*height;
        std::vector<uint8_t> occupied(pixels);
        for(size_t p=0;p<pixels;++p) occupied[p]=color[4*p+3]!=0;
        struct Image { std::vector<uint8_t> color,depth; unsigned x0=~0u,y0=~0u,x1=0,y1=0; size_t count=0; };
        std::array<Image,Count> images;
        // Compute novelty against the original six observations, never against
        // patch pixels that happen to share the same texture allocation.
        for(unsigned view=0;view<Count;++view)
        {
            auto& image=images[view];image.color.assign(size_t(size)*size*4,0);image.depth.assign(size_t(size)*size*16,0);
            if(!extraColor[view] || !extraDepth[view]) continue;
            const auto d=Direction(view),right=Right(view),up=Up(view);
            for(unsigned y=0;y<size;++y) for(unsigned x=0;x<size;++x)
            {
                const size_t at=size_t(y)*size+x;
                if(extraColor[view][4*at+3]/255.f<cutoff) continue;
                float depth;std::memcpy(&depth,extraDepth[view]+16*at+12,4);
                if(!std::isfinite(depth) || depth<0 || depth>1) continue;
                const float u=2.f*(x+.5f)/size-1,v=1-2.f*(y+.5f)/size,h=1-2*depth;
                Shell::Point position;
                for(unsigned a=0;a<3;++a) position[a]=right[a]*u+up[a]*v+d[a]*h;
                bool represented=false;
                for(unsigned face=0;face<6 && !represented;++face)
                {
                    const int sx=int(std::floor((Shell::Dot(position,Shell::Right(face))*.5f+.5f)*size));
                    const int sy=int(std::floor((-Shell::Dot(position,Shell::Up(face))*.5f+.5f)*size));
                    if(sx<0 || sy<0 || sx>=int(size) || sy>=int(size)) continue;
                    const size_t p=size_t(face/3*pitch+2+sy)*width+face%3*pitch+2+sx;
                    if(color[4*p+3]/255.f<cutoff) continue;
                    float primary;std::memcpy(&primary,normalDepth+16*p+12,4);
                    const float sign=face%2 ? -1.f : 1.f;
                    represented=std::abs(sign*position[face/2]-extents[face/2]*(1-2*primary))<=1.f/size;
                }
                if(represented) continue;
                std::memcpy(image.color.data()+4*at,extraColor[view]+4*at,4);
                std::memcpy(image.depth.data()+16*at,extraDepth[view]+16*at,16);
                image.x0=std::min(image.x0,x);image.x1=std::max(image.x1,x);
                image.y0=std::min(image.y0,y);image.y1=std::max(image.y1,y);++image.count;
            }
            result.novel+=image.count;
        }
        for(unsigned view=0;view<Count;++view)
        {
            const auto& image=images[view];if(!image.count) continue;
            const unsigned cropW=image.x1-image.x0+1,cropH=image.y1-image.y0+1;
            // Quarter-size linear budget, preserving aspect ratio. At most four
            // cropped patches; skip instead of increasing the atlas allocation.
            const float scale=std::min(1.f,float(std::max(8u,size/4))/std::max(cropW,cropH));
            const unsigned w=std::max(1u,unsigned(std::ceil(cropW*scale))),h=std::max(1u,unsigned(std::ceil(cropH*scale)));
            unsigned px=0,py=0;bool found=false;
            for(unsigned tile=0;tile<6 && !found;++tile)
            {
                for(unsigned y=tile/3*pitch+2;y+h+4<=tile/3*pitch+size+2 && !found;y+=2)
                for(unsigned x=tile%3*pitch+2;x+w+4<=tile%3*pitch+size+2 && !found;x+=2)
                {
                    bool empty=true;
                    for(unsigned yy=0;yy<h+4 && empty;++yy) for(unsigned xx=0;xx<w+4;++xx)
                        if(occupied[size_t(y+yy)*width+x+xx]) { empty=false;break; }
                    if(empty) { px=x+2;py=y+2;found=true; }
                }
            }
            if(!found) { ++result.skipped;continue; }
            Patch patch;patch.view=view;patch.atlas={float(px),float(py),float(w),float(h)};
            patch.capture={float(image.x0)/size,float(image.y0)/size,float(cropW)/size,float(cropH)/size};
            patch.range={1,-1,float(view),0};
            // Coverage-preserving reduction: choose the frontmost covered sample
            // in each source footprint; never average across hidden layers.
            for(unsigned y=0;y<h;++y) for(unsigned x=0;x<w;++x)
            {
                float best=2;size_t selected=0;bool valid=false;
                const unsigned sx0=image.x0+x*cropW/w,sy0=image.y0+y*cropH/h;
                const unsigned sx1=image.x0+(x+1)*cropW/w,sy1=image.y0+(y+1)*cropH/h;
                for(unsigned sy=sy0;sy<std::max(sy0+1,sy1);++sy) for(unsigned sx=sx0;sx<std::max(sx0+1,sx1);++sx)
                {
                    const size_t p=size_t(sy)*size+sx;
                    if(image.color[4*p+3]/255.f<cutoff) continue;
                    float depth;std::memcpy(&depth,image.depth.data()+16*p+12,4);
                    if(depth<best) { best=depth;selected=p;valid=true; }
                }
                if(!valid) continue;
                const size_t dst=size_t(py+y)*width+px+x;
                std::memcpy(color+4*dst,image.color.data()+4*selected,4);
                std::memcpy(normalDepth+16*dst,image.depth.data()+16*selected,16);
                patch.range[0]=std::min(patch.range[0],1-2*best);patch.range[1]=std::max(patch.range[1],1-2*best);++patch.samples;
            }
            for(unsigned y=0;y<h+4;++y) for(unsigned x=0;x<w+4;++x)
            {
                const size_t dst=size_t(py-2+y)*width+px-2+x;
                occupied[dst]=1;
                if(x>=2 && y>=2 && x<w+2 && y<h+2) continue;
                const size_t src=size_t(py+std::clamp(int(y)-2,0,int(h)-1))*width+px+std::clamp(int(x)-2,0,int(w)-1);
                std::memcpy(color+4*dst,color+4*src,4);std::memcpy(normalDepth+16*dst,normalDepth+16*src,16);
            }
            result.patches[result.count++]=patch;
        }
        return result;
    }
}
