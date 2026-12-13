#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace BoxImpostor::VolumeOptimization
{
    using Dims = std::array<uint32_t, 3>;
    constexpr uint32_t BrickSize = 8, Pitch = BrickSize + 2;
    inline size_t Count(Dims d) { return size_t(d[0])*d[1]*d[2]; }
    inline size_t Index(Dims d, uint32_t x, uint32_t y, uint32_t z) { return (size_t(z)*d[1]+y)*d[0]+x; }
    inline Dims Grid(Dims d) { return {(d[0]+7)/8,(d[1]+7)/8,(d[2]+7)/8}; }
    struct Layout
    {
        Dims grid{}, atlas{};
        std::vector<uint32_t> indices;
        uint32_t occupied=0;
    };
    // Include the full interpolation halo. A zero core with a nonzero neighbor
    // must still exist, including with the sub-cell center coordinate warp.
    template<class Bytes> inline Layout Build(const Bytes& color, Dims d)
    {
        if (!d[0] || !d[1] || !d[2] || color.size()!=Count(d)*4) throw std::runtime_error("Invalid occupancy dimensions");
        Layout out; out.grid=Grid(d); out.indices.resize(Count(out.grid));
        for(uint32_t z=0;z<out.grid[2];++z) for(uint32_t y=0;y<out.grid[1];++y) for(uint32_t x=0;x<out.grid[0];++x)
        {
            bool covered=false;
            for(int dz=-2;dz<int(BrickSize)+2&&!covered;++dz)
                for(int dy=-2;dy<int(BrickSize)+2&&!covered;++dy)
                    for(int dx=-2;dx<int(BrickSize)+2;++dx)
                    {
                        const int sx=int(x*BrickSize)+dx,sy=int(y*BrickSize)+dy,sz=int(z*BrickSize)+dz;
                        if(sx<0||sy<0||sz<0||sx>=int(d[0])||sy>=int(d[1])||sz>=int(d[2])) continue;
                        if(color[Index(d,uint32_t(sx),uint32_t(sy),uint32_t(sz))*4+3]) { covered=true;break; }
                    }
            if(covered) out.indices[Index(out.grid,x,y,z)]=++out.occupied;
        }
        const uint32_t side=std::max(1u,uint32_t(std::ceil(std::cbrt(double(out.occupied)))));
        const uint32_t rows=std::max(1u,std::min(side,(out.occupied+side-1)/side));
        const uint32_t layers=std::max(1u,(out.occupied+side*rows-1)/(side*rows));
        out.atlas={side*Pitch,rows*Pitch,layers*Pitch};
        return out;
    }
    inline std::vector<uint8_t> Lookup(const Layout& layout, bool indices)
    {
        std::vector<uint8_t> bytes(layout.indices.size()*4);
        for(size_t i=0;i<layout.indices.size();++i)
        {
            const uint32_t value=indices?layout.indices[i]:uint32_t(layout.indices[i]!=0);
            for(uint32_t c=0;c<4;++c) bytes[i*4+c]=uint8_t(value>>(c*8));
        }
        return bytes;
    }
    template<class Bytes> inline std::vector<uint8_t> Pack(const Bytes& input, Dims d, const Layout& layout)
    {
        if(input.size()!=Count(d)*4) throw std::runtime_error("Invalid brick channel dimensions");
        std::vector<uint8_t> out(Count(layout.atlas)*4);
        const uint32_t nx=layout.atlas[0]/Pitch,ny=layout.atlas[1]/Pitch;
        for(uint32_t z=0;z<layout.grid[2];++z) for(uint32_t y=0;y<layout.grid[1];++y) for(uint32_t x=0;x<layout.grid[0];++x)
        {
            const uint32_t encoded=layout.indices[Index(layout.grid,x,y,z)]; if(!encoded) continue;
            const uint32_t slot=encoded-1,ox=(slot%nx)*Pitch,oy=((slot/nx)%ny)*Pitch,oz=(slot/(nx*ny))*Pitch;
            for(uint32_t dz=0;dz<Pitch;++dz) for(uint32_t dy=0;dy<Pitch;++dy) for(uint32_t dx=0;dx<Pitch;++dx)
            {
                const uint32_t sx=uint32_t(std::clamp(int(x*BrickSize+dx)-1,0,int(d[0])-1));
                const uint32_t sy=uint32_t(std::clamp(int(y*BrickSize+dy)-1,0,int(d[1])-1));
                const uint32_t sz=uint32_t(std::clamp(int(z*BrickSize+dz)-1,0,int(d[2])-1));
                const size_t a=Index(d,sx,sy,sz)*4,b=Index(layout.atlas,ox+dx,oy+dy,oz+dz)*4;
                for(uint32_t c=0;c<4;++c) out[b+c]=input[a+c];
            }
        }
        return out;
    }
    inline Dims Half(Dims d) { return {std::max(1u,d[0]/2),std::max(1u,d[1]/2),std::max(1u,d[2]/2)}; }
    template<class Bytes> inline std::vector<uint8_t> Reduce(const Bytes& input, Dims d)
    {
        const auto t=Half(d); std::vector<uint8_t> out(Count(t)*4);
        for(uint32_t z=0;z<t[2];++z) for(uint32_t y=0;y<t[1];++y) for(uint32_t x=0;x<t[0];++x)
            for(uint32_t c=0;c<4;++c)
            {
                uint32_t sum=0,n=0;
                for(uint32_t sz=z*d[2]/t[2];sz<(z+1)*d[2]/t[2];++sz)
                    for(uint32_t sy=y*d[1]/t[1];sy<(y+1)*d[1]/t[1];++sy)
                        for(uint32_t sx=x*d[0]/t[0];sx<(x+1)*d[0]/t[0];++sx)
                        { sum+=input[Index(d,sx,sy,sz)*4+c];++n; }
                out[Index(t,x,y,z)*4+c]=uint8_t((sum+n/2)/n);
            }
        return out;
    }
    inline uint64_t MipBytes(Dims d)
    {
        uint64_t bytes=0;
        for(;;) { bytes+=Count(d)*4; if(d==Dims{1,1,1}) return bytes; d=Half(d); }
    }
}
