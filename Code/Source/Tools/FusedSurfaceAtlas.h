#pragma once
#include "SourceSurfaceBake.h"
#include <unordered_map>
#include <map>

namespace BoxImpostor::FusedSurfaceAtlas
{
    // This texture is structured data, not an image. The default Blackman-Harris
    // import filter changes base-level values even when mipmaps are disabled.
    // In particular it turns zero-radius branch records into false leaves.
    constexpr const char* ImportSettings=R"xml(<ObjectStream version="3">
    <Class name="TextureSettings" version="1" type="{980132FF-C450-425D-8AE0-BD96A8486177}">
        <Class name="AZ::Uuid" field="PresetID" value="{6D75F093-C826-437A-AD94-8631A5A4E8A2}" type="{E152C105-A133-4D03-BBF8-3D4B2FBA3E2A}"/>
        <Class name="bool" field="EnableMipmap" value="false" type="{A0CA880C-AFE4-43CB-926C-59AC48496112}"/>
        <Class name="ImageProcessingAtom::MipGenType" field="MipMapGenType" value="0" type="{8524F650-1417-44DA-BBB0-C707A7A1A709}"/>
        <Class name="bool" field="EngineReduce" value="true" type="{A0CA880C-AFE4-43CB-926C-59AC48496112}"/>
        <Class name="bool" field="MaintainAlphaCoverage" value="false" type="{A0CA880C-AFE4-43CB-926C-59AC48496112}"/>
    </Class>
</ObjectStream>)xml";
    using Shell::Point;
    inline Point Add(Point a,Point b){return {a[0]+b[0],a[1]+b[1],a[2]+b[2]};}
    inline Point Sub(Point a,Point b){return SourceSurfaceBake::Sub(a,b);}
    inline Point Mul(Point a,float s){return {a[0]*s,a[1]*s,a[2]*s};}
    inline Point Tangent(Point n)
    {return Shell::Unit(SourceSurfaceBake::Cross(std::abs(n[2])<.9f?Point{0,0,1}:Point{0,1,0},n));}
    // Match the runtime rule: a candidate plane must agree with the measured
    // source depth at its nearest native texel. Correct for the texel-to-hit
    // slope using geometry directions, never the shading normal texture.
    inline bool Supported(Point p,Point normal,unsigned view,unsigned n,unsigned layout,
        const uint8_t* color,const uint8_t* depth,float cutoff)
    {
        const auto outward=CornerViews::Direction(view,layout),right=CornerViews::Right(view,layout),up=CornerViews::Up(view,layout);
        const float x=(Shell::Dot(p,right)*.5f+.5f)*n-.5f,y=(-Shell::Dot(p,up)*.5f+.5f)*n-.5f;
        const int ix=int(std::floor(x+.5f)),iy=int(std::floor(y+.5f));
        if(ix<0||iy<0||ix>=int(n)||iy>=int(n))return false;
        const unsigned pitch=n+4,width=7*pitch;
        const size_t at=(size_t(view/7)*pitch+unsigned(iy)+2)*width+(view%7)*pitch+unsigned(ix)+2;
        if(color[4*at+3]/255.f<cutoff)return false;
        float d;std::memcpy(&d,depth+16*at+12,4);
        const float denominator=Shell::Dot(normal,outward);
        if(!std::isfinite(d)||std::abs(denominator)<.19f)return false;
        const float predicted=1-2*d-
            (Shell::Dot(normal,right)*(x-ix)-Shell::Dot(normal,up)*(y-iy))*2/n/denominator;
        return std::abs(predicted-Shell::Dot(p,outward))<=.75f/n+.001f;
    }
    struct Patch
    {
        Point center{},normal{},right{},up{};float rx=0,ry=0,quality=0;
        unsigned view=0,x=0,y=0,component=0;
    };
    struct Node {Point lo{},hi{};unsigned skip=0;int patch=-1;};
    struct Result
    {
        unsigned width=1024,height=0,gridResolution=256;
        size_t observations=0,merged=0,rejected=0,occupiedCells=0;
        std::vector<Patch> patches;
        std::vector<Node> nodes;
        std::vector<float> pixels;
    };
    inline void Bounds(const Patch& p,Point& lo,Point& hi)
    {
        for(unsigned a=0;a<3;++a)
        {
            // Covers the entire live footprint scale range plus half-float
            // bounding-box roundoff. Centers have a separate residual encoding.
            const float extent=2*(std::abs(p.right[a])*p.rx+std::abs(p.up[a])*p.ry)+.002f;
            lo[a]=p.center[a]-extent;hi[a]=p.center[a]+extent;
        }
    }
    inline void Finish(Result& r,unsigned /*n*/)
    {
        std::vector<unsigned> order(r.patches.size());std::iota(order.begin(),order.end(),0u);
        const auto build=[&](auto&& self,unsigned begin,unsigned end)->unsigned
        {
            Node node;node.lo={1e20f,1e20f,1e20f};node.hi={-1e20f,-1e20f,-1e20f};
            for(unsigned i=begin;i<end;++i)
            {
                Point lo,hi;Bounds(r.patches[order[i]],lo,hi);
                for(unsigned a=0;a<3;++a){node.lo[a]=std::min(node.lo[a],lo[a]);node.hi[a]=std::max(node.hi[a],hi[a]);}
            }
            const unsigned id=unsigned(r.nodes.size());r.nodes.push_back(node);
            if(end-begin==1)r.nodes[id].patch=int(order[begin]);
            else
            {
                unsigned axis=0;for(unsigned a=1;a<3;++a)if(node.hi[a]-node.lo[a]>node.hi[axis]-node.lo[axis])axis=a;
                const unsigned mid=(begin+end)/2;
                std::nth_element(order.begin()+begin,order.begin()+mid,order.begin()+end,[&](unsigned a,unsigned b)
                {return r.patches[a].center[axis]<r.patches[b].center[axis];});
                self(self,begin,mid);self(self,mid,end);
            }
            r.nodes[id].skip=unsigned(r.nodes.size());return id;
        };
        if(!order.empty())build(build,0,unsigned(order.size()));
        if(r.nodes.size()>=(1u<<20)){r.nodes.clear();r.pixels.clear();r.height=0;return;}
        while((1+r.nodes.size()*6+r.width-1)/r.width>4096)r.width*=2;
        r.height=std::max(1u,unsigned((1+r.nodes.size()*6+r.width-1)/r.width));
        r.pixels.assign(size_t(r.width)*r.height*4,0);
        r.pixels[0]=123;r.pixels[1]=1;r.pixels[2]=float(r.nodes.size()%1024);r.pixels[3]=float(r.nodes.size()/1024);
        for(unsigned i=0;i<r.nodes.size();++i)
        {
            const auto& node=r.nodes[i];float* out=r.pixels.data()+(1+size_t(i)*6)*4;
            for(unsigned a=0;a<3;++a){out[a]=node.lo[a];out[4+a]=node.hi[a];}
            out[3]=float(node.skip%1024);out[7]=float(node.skip/1024);
            if(node.patch<0)continue;
            const auto& p=r.patches[unsigned(node.patch)];
            for(unsigned a=0;a<3;++a)
            {
                const float high=std::floor(p.center[a]*512)/512;
                out[8+a]=high;out[12+a]=p.normal[a];out[20+a]=(p.center[a]-high)*512;
            }
            out[11]=p.rx;out[15]=p.ry;
            // Integer texel coordinates and split center values survive RGBA16F.
            out[16]=float(p.x);out[17]=float(p.y);out[18]=float(p.view);
            out[23]=std::abs(p.normal[2])<.9f?1.f:0.f;
        }
    }
    inline bool BoxHit(Point origin,Point ray,Point lo,Point hi,float low,float high)
    {
        for(unsigned a=0;a<3;++a)
        {
            if(std::abs(ray[a])<1e-10f){if(origin[a]<lo[a]||origin[a]>hi[a])return false;continue;}
            float x=(lo[a]-origin[a])/ray[a],y=(hi[a]-origin[a])/ray[a];if(x>y)std::swap(x,y);
            low=std::max(low,x);high=std::min(high,y);if(low>high)return false;
        }
        return true;
    }
    // CPU counterpart for traversal/coverage proof, independent of the GPU build.
    inline float Trace(const Result& r,Point origin,Point ray,float scale=1.05f,
        unsigned n=0,const uint8_t* color=nullptr,const uint8_t* depth=nullptr,float cutoff=.5f)
    {
        float closest=1e20f;unsigned cursor=0;
        while(cursor<r.nodes.size())
        {
            const auto& node=r.nodes[cursor];
            if(!BoxHit(origin,ray,node.lo,node.hi,0,closest)){cursor=node.skip;continue;}
            if(node.patch<0){++cursor;continue;}
            const auto& p=r.patches[unsigned(node.patch)];const float denominator=Shell::Dot(ray,p.normal);
            if(std::abs(denominator)>1e-8f)
            {
                const float t=Shell::Dot(Sub(p.center,origin),p.normal)/denominator;
                const auto delta=Sub(Add(origin,Mul(ray,t)),p.center);
                if(t>=0&&t<closest&&std::abs(Shell::Dot(delta,p.right))<=p.rx*scale&&
                    std::abs(Shell::Dot(delta,p.up))<=p.ry*scale&&
                    (!color||Supported(Add(origin,Mul(ray,t)),p.normal,p.view,n,8,color,depth,cutoff)))closest=t;
            }
            cursor=node.skip;
        }
        return closest;
    }
}
