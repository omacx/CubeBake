#pragma once
#include "CornerViews.h"
namespace BoxImpostor::CaptureOwnership
{
    using Shell::Point;
    using std::abs;
    #include "../../../Assets/Shaders/BoxImpostor/SurfacePatch.azsli"
    struct Sample { Point position{},normal{}; bool valid=false; };
    struct Result
    {
        std::vector<float> pixels;
        size_t assigned=0,connectedVertices=0;
        std::array<size_t,14> claimed{},covered{};
    };
    class Atlas
    {
        unsigned n,layout,width;
        const uint8_t* color;const uint8_t* depth;float cutoff;
        bool Height(unsigned view,int x,int y,float& h) const
        {
            h=0;
            if(x<0||y<0||x>=int(n)||y>=int(n))return false;
            const size_t at=(size_t(view/CornerViews::Columns(layout))*(n+4)+2+y)*width+
                (view%CornerViews::Columns(layout))*(n+4)+2+x;
            if(color[4*at+3]/255.f<cutoff)return false;
            float d;std::memcpy(&d,depth+16*at+12,4);h=1-2*d;
            return std::isfinite(h)&&abs(h)<=1;
        }
    public:
        Atlas(unsigned resolution,unsigned captureLayout,const uint8_t* rgba,const uint8_t* normalDepth,float alphaCutoff):
            n(resolution),layout(captureLayout),width(CornerViews::Columns(layout)*(n+4)),color(rgba),depth(normalDepth),cutoff(alphaCutoff){}
        Sample Read(unsigned view,float u,float v,bool interior=true) const
        {
            Sample s;const float x=(u*.5f+.5f)*n,y=(v*.5f+.5f)*n;
            const int ix=int(std::floor(x)),iy=int(std::floor(y));float h;
            if(!Height(view,ix,iy,h))return s;
            if(interior)
                for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)
                {float ignored;if(!Height(view,ix+dx,iy+dy,ignored))return s;}
            float slopes[2]{};
            for(unsigned a=0;a<2;++a)
            {
                const int dx=a==0?1:0,dy=a==1?1:0;
                float l,r,ll,rr;
                const bool hl=Height(view,ix-dx,iy-dy,l),hr=Height(view,ix+dx,iy+dy,r);
                const bool hll=Height(view,ix-2*dx,iy-2*dy,ll),hrr=Height(view,ix+2*dx,iy+2*dy,rr);
                slopes[a]=SurfacePatchSlope(h,l,r,ll,rr,hl,hr,hll,hrr,2.f/n);
            }
            const float value=SurfacePatchHeight(h,slopes[0],slopes[1],x-(ix+.5f),y-(iy+.5f));
            s.position=CornerViews::Position(view,u,-v,(1-value)*.5f,layout);
            const auto out=CornerViews::Direction(view,layout),right=CornerViews::Right(view,layout),up=CornerViews::Up(view,layout);
            for(unsigned a=0;a<3;++a)s.normal[a]=out[a]-right[a]*slopes[0]*n*.5f+up[a]*slopes[1]*n*.5f;
            s.normal=Shell::Unit(s.normal);s.valid=true;return s;
        }
        Result Build() const
        {
            Result result;result.pixels.resize(size_t(width)*2*(n+4)*4);
            const unsigned count=CornerViews::Count(layout);
            for(unsigned view=0;view<count;++view)for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x)
            {
                const float u=(x+.5f)*2/n-1,v=(y+.5f)*2/n-1;
                const auto source=Read(view,u,v,false);
                if(!source.valid)continue;
                ++result.covered[view];
                unsigned owner=view;
                // Capture order is the ownership order. Earlier captures may
                // cover this patch; later captures can never steal it.
                for(unsigned other=0;other<(layout==3?0u:view);++other)
                {
                    if(Shell::Dot(source.normal,CornerViews::Direction(other,layout))<.3f)continue;
                    bool covered=true;
                    for(unsigned witness=0;witness<5&&covered;++witness)
                    {
                        const float du=witness==1?-.8f/n:witness==2?.8f/n:0;
                        const float dv=witness==3?-.8f/n:witness==4?.8f/n:0;
                        const auto from=Read(view,u+du,v+dv);
                        if(!from.valid){covered=false;break;}
                        const auto to=Read(other,Shell::Dot(from.position,CornerViews::Right(other,layout)),
                            -Shell::Dot(from.position,CornerViews::Up(other,layout)));
                        if(!to.valid||Shell::Dot(from.normal,to.normal)<.9f){covered=false;break;}
                        float distance2=0;
                        for(unsigned a=0;a<3;++a){const float delta=from.position[a]-to.position[a];distance2+=delta*delta;}
                        if(distance2>2.25f/(n*n)){covered=false;break;}
                        // Only an already retained patch may claim new coverage.
                        const float tu=Shell::Dot(from.position,CornerViews::Right(other,layout));
                        const float tv=-Shell::Dot(from.position,CornerViews::Up(other,layout));
                        const int tx=int(std::floor((tu*.5f+.5f)*n)),ty=int(std::floor((tv*.5f+.5f)*n));
                        if(tx<0||ty<0||tx>=int(n)||ty>=int(n)){covered=false;break;}
                        const size_t target=(size_t(other/CornerViews::Columns(layout))*(n+4)+2+ty)*width+
                            (other%CornerViews::Columns(layout))*(n+4)+2+tx;
                        if(result.pixels[4*target]!=float(other+1))covered=false;
                    }
                    if(covered){owner=other;break;}
                }
                const size_t at=(size_t(view/CornerViews::Columns(layout))*(n+4)+2+y)*width+
                    (view%CornerViews::Columns(layout))*(n+4)+2+x;
                result.pixels[4*at]=float(owner+1);
                result.pixels[4*at+1]=1.f; // Sequential surface ownership schema.
                if(owner==view)++result.claimed[view];else ++result.assigned;
            }
            // Shared grid vertices join neighboring texel footprints.
            // Four tangent predictions must agree before sharing a corner.
            for(unsigned view=0;view<count;++view)for(unsigned y=0;y<=n;++y)for(unsigned x=0;x<=n;++x)
            {
                float sum=0,low=1e20f,high=-1e20f;bool supported=true;
                const float u=x*2.f/n-1,v=y*2.f/n-1;
                const auto out=CornerViews::Direction(view,layout),right=CornerViews::Right(view,layout),up=CornerViews::Up(view,layout);
                for(int dy=-1;dy<=0;++dy)for(int dx=-1;dx<=0;++dx)
                {
                    const int sx=int(x)+dx,sy=int(y)+dy;
                    if(sx<0||sy<0||sx>=int(n)||sy>=int(n)){supported=false;continue;}
                    const auto sample=Read(view,(sx+.5f)*2/n-1,(sy+.5f)*2/n-1,false);
                    if(!sample.valid){supported=false;continue;}
                    const float denominator=Shell::Dot(sample.normal,out);
                    if(denominator<1e-5f){supported=false;continue;}
                    const float value=(Shell::Dot(sample.position,sample.normal)-u*Shell::Dot(right,sample.normal)+
                        v*Shell::Dot(up,sample.normal))/denominator;
                    sum+=value;low=std::min(low,value);high=std::max(high,value);
                }
                if(!supported || high-low>2.f/n)continue;
                const size_t at=(size_t(view/CornerViews::Columns(layout))*(n+4)+2+y)*width+
                    (view%CornerViews::Columns(layout))*(n+4)+2+x;
                result.pixels[4*at+2]=sum*.25f;
                result.pixels[4*at+3]=1.f;
                ++result.connectedVertices;
            }
            return result;
        }
    };
}

