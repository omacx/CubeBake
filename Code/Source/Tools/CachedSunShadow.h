#pragma once
#include "SixViewShell.h"
namespace BoxImpostor::CachedSunShadow
{
    constexpr unsigned Resolution=128;
    struct Basis { Shell::Point direction,right,up; };
    inline Basis MakeBasis(Shell::Point direction)
    {
        direction=Shell::Unit(direction);
        const auto right=Shell::Unit(std::abs(direction[2])>.99f ? Shell::Point{direction[2],0,-direction[0]} : Shell::Point{-direction[1],direction[0],0});
        const Shell::Point up{direction[1]*right[2]-direction[2]*right[1],direction[2]*right[0]-direction[0]*right[2],direction[0]*right[1]-direction[1]*right[0]};
        return {direction,right,up};
    }
    template<class Query> std::vector<float> Build(const Basis& basis,Query query)
    {
        std::vector<float> image(size_t(Resolution)*Resolution*4,0);
        for(unsigned y=0;y<Resolution;++y) for(unsigned x=0;x<Resolution;++x)
        {
            const float u=2.f*(x+.5f)/Resolution-1,v=1-2.f*(y+.5f)/Resolution;
            Shell::Point origin,ray;
            for(unsigned a=0;a<3;++a) { origin[a]=basis.right[a]*u+basis.up[a]*v+2*basis.direction[a];ray[a]=-basis.direction[a]; }
            float distance=0;const bool hit=query(origin,ray,distance);
            const size_t pixel=(size_t(y)*Resolution+x)*4;
            image[pixel]=hit && std::isfinite(distance) && distance>=0 && distance<=4 ? 2-distance : -2.f;
            image[pixel+3]=1;
        }
        return image;
    }
    inline float Visibility(const Basis& basis,const float* image,Shell::Point point,float strength,float bias)
    {
        const float u=Shell::Dot(point,basis.right)*.5f+.5f,v=-Shell::Dot(point,basis.up)*.5f+.5f;
        if(u<0||u>1||v<0||v>1)return 1;
        const float receiver=Shell::Dot(point,basis.direction)+std::clamp(bias,.1f,4.f)*(2.f/Resolution);
        const float x=u*Resolution-.5f,y=v*Resolution-.5f;
        const int ix=int(std::floor(x)),iy=int(std::floor(y));
        const float fx=x-ix,fy=y-iy;
        float lit=0;
        for(int dy=0;dy<2;++dy)for(int dx=0;dx<2;++dx)
        {
            const int px=ix+dx,py=iy+dy;
            const bool outside=px<0||py<0||px>=int(Resolution)||py>=int(Resolution);
            const float weight=(dx?fx:1-fx)*(dy?fy:1-fy);
            if(outside||receiver>=image[(size_t(py)*Resolution+px)*4])lit+=weight;
        }
        return 1-std::clamp(strength,0.f,1.f)*(1-lit);
    }
    inline float DecodeAmbient(uint8_t value)
    { const float f=value/255.f;return std::exp2(16*f*f)-1.f; }
    inline float LinearFromSrgb(uint8_t value)
    { const float f=value/255.f;return f<=.04045f?f/12.92f:std::pow((f+.055f)/1.055f,2.4f); }
    inline uint8_t SrgbFromLinear(float value)
    { const float f=std::clamp(value,0.f,1.f);return uint8_t(std::round(255*(f<=.0031308f?12.92f*f:1.055f*std::pow(f,1.f/2.4f)-.055f))); }
    inline float BakedChannel(uint8_t color,uint8_t ambient,uint8_t direct,float sun,float visibility)
    { return LinearFromSrgb(color)*(DecodeAmbient(ambient)+direct/255.f*sun*visibility); }
}
