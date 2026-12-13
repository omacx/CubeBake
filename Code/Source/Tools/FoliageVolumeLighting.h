#pragma once
#include "ConnectedSurfaceAtlas.h"
#include <array>
#include <cstdint>
#include <vector>
#include <cmath>

namespace BoxImpostor::FoliageVolumeLighting
{
    using namespace ConnectedSurfaceAtlas;
    constexpr unsigned Resolution=64,Subcells=4;
    // Each voxel stores three projected alpha-coverage masks, one per axis.
    // Union, rather than summation, prevents repeated camera observations
    // making one leaf more opaque. This grid is discarded after the bake.
    struct Cell {std::array<uint16_t,3> mask{};};
    struct Grid
    {
        std::vector<Cell> cells=std::vector<Cell>(size_t(Resolution)*Resolution*Resolution);
        static size_t Index(int x,int y,int z){return (size_t(z)*Resolution+y)*Resolution+x;}
        static int Coordinate(float p,unsigned scale)
        {return std::clamp(int(std::floor((p*.5f+.5f)*scale)),0,int(scale)-1);}
        void Add(Point p)
        {
            if(!std::isfinite(p[0])||!std::isfinite(p[1])||!std::isfinite(p[2]))return;
            int q[3];for(unsigned a=0;a<3;++a){if(p[a]<-1||p[a]>1)return;q[a]=Coordinate(p[a],Resolution*Subcells);}
            auto& cell=cells[Index(q[0]/Subcells,q[1]/Subcells,q[2]/Subcells)];
            for(unsigned a=0;a<3;++a)
            {
                const unsigned u=q[(a+1)%3]%Subcells,v=q[(a+2)%3]%Subcells;
                cell.mask[a]|=uint16_t(1u<<(u+Subcells*v));
            }
        }
        static unsigned Bits(uint16_t mask)
        {unsigned n=0;while(mask){mask=uint16_t(mask&(mask-1));++n;}return n;}
        std::array<float,6> Visibility(Point p)const
        {
            std::array<float,6> result{};
            const int origin[3]={Coordinate(p[0],Resolution),Coordinate(p[1],Resolution),Coordinate(p[2],Resolution)};
            for(unsigned axis=0;axis<3;++axis)for(unsigned sign=0;sign<2;++sign)
            {
                int q[3]={origin[0],origin[1],origin[2]};
                const int step=sign?-1:1;
                float T=1;
                // Begin outside the receiver voxel so a leaf does not darken
                // itself. The projected coverage approximates extinction.
                for(q[axis]+=step;q[axis]>=0&&q[axis]<int(Resolution);q[axis]+=step)
                {
                    const unsigned covered=Bits(cells[Index(q[0],q[1],q[2])].mask[axis]);
                    T*=1.f-.55f*float(covered)/(Subcells*Subcells);
                    if(T<.005f){T=0;break;}
                }
                result[axis*2+sign]=T;
            }
            return result;
        }
    };
    // Two unused FP16 lanes in each existing surface vertex. All integers
    // below 1024 are exact. 512 is a schema marker; old bakes contain zero.
    inline std::array<float,2> Encode(const std::array<float,6>& visibility)
    {
        unsigned packed[2]={512u,0u};
        for(unsigned i=0;i<6;++i)packed[i/3]|=unsigned(std::round(std::clamp(visibility[i],0.f,1.f)*7))<<(3*(i%3));
        return {float(packed[0]),float(packed[1])};
    }
    inline std::array<float,6> Decode(std::array<float,2> packed)
    {
        std::array<float,6> v{};
        for(unsigned i=0;i<6;++i)v[i]=float((unsigned(packed[i/3])>>(3*(i%3)))&7u)/7;
        return v;
    }
    struct Report{size_t sections=0,gridBytes=0;float meanVisibility=0;};
    inline Report Bake(Surface& surface,unsigned n,unsigned layout,const uint8_t* color,const uint8_t* depth,float cutoff,
        const std::atomic<bool>* cancel=nullptr)
    {
        Report result;
        if(!surface.valid||!surface.foliage||!n||!color||!depth)return result;
        Grid grid;result.gridBytes=grid.cells.size()*sizeof(Cell);
        const unsigned pitch=n+4,width=7*pitch;
        for(unsigned view=0;view<CornerViews::Count(layout);++view)
        {
            if(!CornerViews::ActiveSlot(view,layout))continue;
            const auto out=CornerViews::Direction(view,layout);
            const auto right=CornerViews::Right(view,layout),up=CornerViews::Up(view,layout);
            for(unsigned y=0;y<n;++y)
            {
                if(cancel&&cancel->load())return {};
                for(unsigned x=0;x<n;++x)
                {
                    const size_t i=(size_t(view/7)*pitch+y+2)*width+view%7*pitch+x+2;
                    if(color[i*4+3]/255.f<cutoff)continue;
                    float values[4];std::memcpy(values,depth+i*16,16);
                    if(!std::isfinite(values[3])||values[3]<0||values[3]>1)continue;
                    const float u=2*(x+.5f)/n-1,v=1-2*(y+.5f)/n;
                    const auto p=CornerViews::Position(view,u,v,values[3],layout);
                    const Point normal{2*values[0]-1,2*values[1]-1,2*values[2]-1};
                    const float facing=Shell::Dot(normal,out);
                    // Reconstruct a few samples of the actual visible texel
                    // footprint instead of treating the card as opaque volume.
                    const float slopeX=std::abs(facing)>.25f?std::clamp(-Shell::Dot(normal,right)/facing,-2.f,2.f):0.f;
                    const float slopeY=std::abs(facing)>.25f?std::clamp(-Shell::Dot(normal,up)/facing,-2.f,2.f):0.f;
                    const unsigned sub=std::clamp((Resolution*Subcells+n-1)/n,1u,4u);
                    for(unsigned sy=0;sy<sub;++sy)for(unsigned sx=0;sx<sub;++sx)
                    {
                        const float dx=2*((sx+.5f)/sub-.5f)/n,dy=2*((sy+.5f)/sub-.5f)/n;
                        grid.Add(Add(p,Add(Mul(right,dx),Add(Mul(up,dy),Mul(out,slopeX*dx+slopeY*dy)))));
                    }
                }
            }
        }
        double sum=0;
        for(const auto& q:surface.quads)
        {
            if(cancel&&cancel->load())return {};
            Point center{};for(unsigned id:q)center=Add(center,Mul(surface.vertices[id].p,.25f));
            const auto transfer=grid.Visibility(center);const auto packed=Encode(transfer);
            for(unsigned id:q){surface.vertices[id].visibilityA=packed[0];surface.vertices[id].visibilityB=packed[1];}
            for(float value:transfer)sum+=value;
            ++result.sections;
        }
        if(result.sections)result.meanVisibility=float(sum/(6*result.sections));
        return result;
    }
}
