#pragma once
#include "SixViewShell.h"
#include <vector>
#include <numeric>
namespace BoxImpostor::StripBounds
{
    struct Band { Shell::Point low{1,1,1},high{-1,-1,-1}; bool valid=false; };
    struct Bounds
    {
        std::array<Band,8> bands{};size_t samples=0;
        void Add(const Shell::Point& p,float padding)
        {
            if(!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) return;
            const unsigned index=unsigned(std::clamp(int((p[2]+1)*4),0,7));
            auto& b=bands[index];b.valid=true;++samples;
            for(unsigned a=0;a<3;++a) { b.low[a]=std::min(b.low[a],p[a]-padding);b.high[a]=std::max(b.high[a],p[a]+padding); }
        }
    };
    // Fit eight conservative 3D clusters to the actual reconstructed
    // sections. Each entire section belongs to exactly one cluster.
    // Existing material bounds slots are reused; no texture is allocated.
    template<class Surface> Bounds FromSurface(const Surface& surface,float padding=.003f)
    {
        Bounds result;if(surface.quads.empty())return result;
        struct Section {Band box;Shell::Point center;};
        std::vector<Section> sections;sections.reserve(surface.quads.size());
        for(const auto& q:surface.quads)
        {
            Section s{};s.box.low={1e20f,1e20f,1e20f};s.box.high={-1e20f,-1e20f,-1e20f};
            for(unsigned v:q)for(unsigned a=0;a<3;++a)
            {
                const float p=surface.vertices[v].p[a];
                s.box.low[a]=std::min(s.box.low[a],p-padding);
                s.box.high[a]=std::max(s.box.high[a],p+padding);
            }
            for(unsigned a=0;a<3;++a)s.center[a]=(s.box.low[a]+s.box.high[a])*.5f;
            s.box.valid=true;sections.push_back(s);
        }
        const auto split=[&](auto&& self,unsigned begin,unsigned end,unsigned slot,unsigned groupCount)->void
        {
            if(begin==end)return;
            Band bounds;bounds.low={1e20f,1e20f,1e20f};bounds.high={-1e20f,-1e20f,-1e20f};
            Shell::Point lo{1e20f,1e20f,1e20f},hi{-1e20f,-1e20f,-1e20f};
            for(unsigned i=begin;i<end;++i)for(unsigned a=0;a<3;++a)
            {bounds.low[a]=std::min(bounds.low[a],sections[i].box.low[a]);bounds.high[a]=std::max(bounds.high[a],sections[i].box.high[a]);lo[a]=std::min(lo[a],sections[i].center[a]);hi[a]=std::max(hi[a],sections[i].center[a]);}
            if(groupCount==1||end-begin==1){bounds.valid=true;result.bands[slot]=bounds;return;}
            unsigned axis=0;for(unsigned a=1;a<3;++a)if(hi[a]-lo[a]>hi[axis]-lo[axis])axis=a;
            const unsigned mid=(begin+end)/2;
            std::nth_element(sections.begin()+begin,sections.begin()+mid,sections.begin()+end,[&](const auto& a,const auto& b){return a.center[axis]<b.center[axis];});
            self(self,begin,mid,slot,groupCount/2);self(self,mid,end,slot+groupCount/2,groupCount/2);
        };
        split(split,0,unsigned(sections.size()),0,8);result.samples=sections.size();return result;
    }
    inline float Front(const Bounds& bounds,const Shell::Point& direction)
    {
        float front=-1e20f;
        for(const auto& b:bounds.bands)if(b.valid)
        {
            float z=0;for(unsigned a=0;a<3;++a)z+=direction[a]*(direction[a]>=0?b.high[a]:b.low[a]);
            front=std::max(front,z);
        }
        return front;
    }
    // Project an object-space AABB onto the billboard plane. Interval arithmetic
    // encloses all perspective rays without assuming that captured depth is flat.
    inline std::array<float,4> Project(const Band& b,const Shell::Point& right,const Shell::Point& up,const Shell::Point& direction,float distance,bool orthographic)
    {
        Shell::Point c,e;for(unsigned a=0;a<3;++a) { c[a]=(b.low[a]+b.high[a])*.5f;e[a]=(b.high[a]-b.low[a])*.5f; }
        const auto radius=[&](const Shell::Point& axis) { return std::abs(axis[0])*e[0]+std::abs(axis[1])*e[1]+std::abs(axis[2])*e[2]; };
        const float z=Shell::Dot(c,direction),zr=radius(direction);
        if(!orthographic && distance<=z+zr+1e-4f) return {-1,-1,1,1};
        const float s0=orthographic ? 1.f : distance/(distance-z+zr),s1=orthographic ? 1.f : distance/(distance-z-zr);
        std::array<float,4> result;
        for(unsigned a=0;a<2;++a)
        {
            const auto axis=a==0 ? right : up;const float v=Shell::Dot(c,axis),r=radius(axis);
            result[a]=std::min({(v-r)*s0,(v-r)*s1,(v+r)*s0,(v+r)*s1});
            result[a+2]=std::max({(v-r)*s0,(v-r)*s1,(v+r)*s0,(v+r)*s1});
        }
        return result;
    }
}

