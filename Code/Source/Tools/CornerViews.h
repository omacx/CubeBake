#pragma once
#include "SixViewShell.h"
namespace BoxImpostor::CornerViews
{
    #include "../../../Assets/Shaders/BoxImpostor/OctantRegions.azsli"
    inline bool ContainsOctant(unsigned view,Shell::Point p)
    {
        return OctantCoordinateInside(p[0],(view&1)!=0) && OctantCoordinateInside(p[1],(view&2)!=0) && OctantCoordinateInside(p[2],(view&4)!=0);
    }
    constexpr float CubeCameraDistance=1.73205080757f;
    inline unsigned Count(unsigned layout) { return layout==3 ? 6u : (layout==2 || layout==4 || layout==6 || layout==7 || layout==8 || layout==9 || layout==10 || layout==11 || layout==12 || layout==13) ? 14u : 8u; }
    inline unsigned Columns(unsigned layout) { return layout==3 ? 3u : (layout==2 || layout==4 || layout==6 || layout==7 || layout==8 || layout==9 || layout==10 || layout==11 || layout==12 || layout==13) ? 7u : 4u; }
    inline unsigned Rows(unsigned) { return 2u; }
    // Source-connected subset captures use the original fourteen-slot
    // coordinate space internally. Schedule only real captures and leave
    // unused slots transparent so the existing atlas and shader indices
    // remain compatible with prior bakes.
    inline unsigned CaptureCount(unsigned layout) { return layout==12?6u:layout==13?8u:Count(layout); }
    inline unsigned CaptureSlot(unsigned frame,unsigned layout) { return layout==12?frame+8:frame; }
    inline bool ActiveSlot(unsigned view,unsigned layout)
    { return view<Count(layout)&&(layout!=12||view>=8)&&(layout!=13||view<8); }

    inline Shell::Point Direction(unsigned view,unsigned layout=1)
    {
        if(layout==3)
        {
            constexpr unsigned axes[]={1,1,0,0,2,2};
            Shell::Point d{};d[axes[view%6]]=view%2 ? -1.f : 1.f;return d;
        }
        if(view<8)
        {
            constexpr float k=.57735026919f;
            return {view&1 ? -k : k,view&2 ? -k : k,view&4 ? -k : k};
        }
        Shell::Point d{};const unsigned face=view-8;d[face/2]=face%2 ? -1.f : 1.f;return d;
    }
    inline Shell::Point Right(unsigned view,unsigned layout=1)
    {
        const auto d=Direction(view,layout);
        return std::abs(d[2])>.99f ? Shell::Point{d[2],0,0} : Shell::Unit({-d[1],d[0],0});
    }
    inline Shell::Point Up(unsigned view,unsigned layout=1)
    {
        const auto d=Direction(view,layout),r=Right(view,layout);
        return {d[1]*r[2]-d[2]*r[1],d[2]*r[0]-d[0]*r[2],d[0]*r[1]-d[1]*r[0]};
    }
    inline Shell::Point Position(unsigned view,float u,float v,float depth,unsigned layout=1)
    {
        const auto d=Direction(view,layout),r=Right(view,layout),up=Up(view,layout);Shell::Point p;
        for(unsigned a=0;a<3;++a) p[a]=r[a]*u+up[a]*v+d[a]*(1-2*depth);return p;
    }
}
