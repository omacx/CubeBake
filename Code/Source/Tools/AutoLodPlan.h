#pragma once
#include <array>
#include <algorithm>
#include <cstring>
#include <cmath>
#include <cstdint>
#include <cstddef>

namespace BoxImpostor::AutoLod
{
    enum class Preset : unsigned { Performance, Balanced, Quality };
    struct Tier { unsigned resolution,layout,detail; float height; bool shadows,volumeLighting; };
    using Plan=std::array<Tier,3>;
    constexpr Plan MakePlan(Preset preset)
    {
        switch(preset)
        {
        case Preset::Performance:return {{{128,11,65,.12f,true,false},{64,13,30,.04f,false,false},{64,12,12,.012f,false,false}}};
        case Preset::Quality:return {{{512,11,100,.25f,true,true},{256,13,60,.08f,true,true},{128,12,28,.025f,false,false}}};
        default:return {{{256,11,100,.18f,true,true},{128,13,40,.06f,true,false},{64,12,18,.02f,false,false}}};
        }
    }
    constexpr float FarBillboardHeight(Preset preset)
    {return preset==Preset::Performance?.004f:preset==Preset::Quality?.010f:.0075f;}
    constexpr unsigned SectionBudget(bool foliage,unsigned detail)
    {return (foliage?8000u:4000u)*std::clamp(detail,10u,100u)/100u;}

    // Reuse only actual source captures, in canonical fourteen-slot order.
    // Every output texel takes color, normal, depth and material from the
    // same visible observation. Do not average across a depth discontinuity.
    template<class Bytes>
    bool ReduceCapture(unsigned sourceN,unsigned targetN,unsigned layout,float cutoff,
        const Bytes& sourceColor,const Bytes& sourceDepth,const Bytes& sourceProperties,
        Bytes& color,Bytes& depth,Bytes& properties,bool cutout=false)
    {
        if(!targetN||sourceN<targetN||sourceN%targetN||layout<11||layout>13)return false;
        const unsigned sp=sourceN+4,tp=targetN+4,sw=7*sp,tw=7*tp,ratio=sourceN/targetN;
        if(sourceColor.size()!=size_t(sw)*2*sp*4||sourceDepth.size()!=size_t(sw)*2*sp*16||
            (!sourceProperties.empty()&&sourceProperties.size()!=sourceColor.size()))return false;
        color.assign(size_t(tw)*2*tp*4,0);depth.assign(size_t(tw)*2*tp*16,0);
        properties.assign(sourceProperties.empty()?0:color.size(),0);
        for(unsigned view=0;view<14;++view)
        {
            if((layout==12&&view<8)||(layout==13&&view>=8))continue;
            for(unsigned y=0;y<tp;++y)for(unsigned x=0;x<tp;++x)
            {
                const unsigned tx=unsigned(std::clamp(int(x)-2,0,int(targetN)-1)),ty=unsigned(std::clamp(int(y)-2,0,int(targetN)-1));
                size_t best=0;bool found=false;float nearest=2.f;unsigned score=0xffffffff,covered=0;
                for(unsigned dy=0;dy<ratio;++dy)for(unsigned dx=0;dx<ratio;++dx)
                {
                    const size_t at=size_t(view/7*sp+2+ty*ratio+dy)*sw+view%7*sp+2+tx*ratio+dx;
                    if(sourceColor[at*4+3]==0||sourceColor[at*4+3]/255.f<cutoff)continue;
                    float z;std::memcpy(&z,sourceDepth.data()+at*16+12,4);
                    if(!std::isfinite(z)||z<0||z>1)continue;
                    ++covered;
                    const unsigned d=unsigned(std::abs(int(2*dx+1)-int(ratio))+std::abs(int(2*dy+1)-int(ratio)));
                    if(!found||z<nearest-1e-6f||(std::abs(z-nearest)<=1e-6f&&d<score))
                    {found=true;best=at;nearest=z;score=d;}
                }
                if(!found)continue;
                // Preserve the fractional silhouette coverage of thin leaves
                // rather than making every partially covered coarse texel solid.
                // Stable 4x4 ordered coverage retains area without frame noise.
                if(cutout&&ratio>1)
                {
                    const unsigned rank=((tx^ty)&1u)*8u+(ty&1u)*4u+(((tx^ty)>>1u)&1u)*2u+((ty>>1u)&1u);
                    if(float(covered)*16 <= (float(rank)+.5f)*float(ratio*ratio))continue;
                }
                const size_t dst=size_t(view/7*tp+y)*tw+view%7*tp+x;
                std::memcpy(color.data()+dst*4,sourceColor.data()+best*4,4);
                std::memcpy(depth.data()+dst*16,sourceDepth.data()+best*16,16);
                if(!properties.empty())std::memcpy(properties.data()+dst*4,sourceProperties.data()+best*4,4);
            }
        }
        return true;
    }
}
