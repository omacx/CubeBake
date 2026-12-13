#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace BoxImpostor::Shell
{
    using Point = std::array<float, 3>;
    inline float Dot(const Point& a, const Point& b)
    {
        return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
    }
    inline Point Unit(Point p)
    {
        const float length = std::sqrt(Dot(p, p));
        if (length > 1e-8f) for (float& value : p) value /= length;
        return p;
    }
    inline Point Right(unsigned face)
    {
        static constexpr Point axes[] = {{0,1,0},{0,-1,0},{-1,0,0},{1,0,0},{1,0,0},{-1,0,0}};
        return axes[face];
    }
    inline Point Up(unsigned face) { return face < 4 ? Point{0,0,1} : Point{0,1,0}; }
    struct Result
    {
        std::array<unsigned, 6> order{};
        std::array<uint32_t, 6> input{}, kept{};
        uint32_t removed = 0;
    };

    // All positions use the bake's single radius, never per-axis box scaling.
    // The RGBA normal/depth buffer is the uncompressed capture, before DDS export.
    class Coverage
    {
    public:
        Coverage(uint32_t size, uint8_t* color, const uint8_t* normalDepth, float cutoff)
            : m_size(size), m_pitch(size+4), m_width(3*m_pitch), m_color(color), m_depth(normalDepth),
              m_cutoff(std::max(cutoff, 1.f/255.f)) {}
        size_t Pixel(unsigned face, unsigned x, unsigned y) const
        {
            return size_t((face/3)*m_pitch+2+y)*m_width + (face%3)*m_pitch+2+x;
        }
        bool Opaque(size_t pixel) const { return m_color[4*pixel+3]/255.f >= m_cutoff; }
        std::array<float,4> Read(size_t pixel) const
        {
            std::array<float,4> value;
            std::memcpy(value.data(), m_depth+16*pixel, 16);
            return value;
        }
        Point Position(unsigned face, unsigned x, unsigned y, float depth) const
        {
            const float u = 2.f*(float(x)+0.5f)/m_size-1.f;
            const float v = 1.f-2.f*(float(y)+0.5f)/m_size;
            const auto right = Right(face), up = Up(face);
            Point p;
            for (unsigned axis=0; axis<3; ++axis) p[axis] = u*right[axis]+v*up[axis];
            p[face/2] = (face%2 == 0 ? 1.f : -1.f)*(1.f-2.f*depth);
            return p;
        }
        static Point Normal(const std::array<float,4>& sample)
        {
            return Unit({2*sample[0]-1, 2*sample[1]-1, 2*sample[2]-1});
        }
        bool InsideSilhouettes(const Point& p) const
        {
            // Use original capture coverage, not its first-surface depth:
            // hidden surfaces may be behind that depth but cannot lie outside
            // the object's silhouette. One pixel guards thin rasterized edges.
            for (unsigned face=0;face<6;++face)
            {
                const int x=int(std::floor((Dot(p,Right(face))*.5f+.5f)*m_size));
                const int y=int(std::floor((-Dot(p,Up(face))*.5f+.5f)*m_size));
                bool covered=false;
                for(int dy=-1;dy<=1 && !covered;++dy) for(int dx=-1;dx<=1;++dx)
                {
                    const int px=x+dx,py=y+dy;
                    if(px>=0 && py>=0 && px<int(m_size) && py<int(m_size) &&
                        Opaque(Pixel(face,unsigned(px),unsigned(py)))) { covered=true;break; }
                }
                if(!covered) return false;
            }
            return true;
        }
        bool Covered(const Point& p, const Point& normal, unsigned face) const
        {
            const float x = (Dot(p, Right(face))*0.5f+0.5f)*m_size-0.5f;
            const float y = (-Dot(p, Up(face))*0.5f+0.5f)*m_size-0.5f;
            const int ix = int(std::floor(x)), iy = int(std::floor(y));
            if (ix<0 || iy<0 || ix+1>=int(m_size) || iy+1>=int(m_size)) return false;
            float depth=0, total=0, nearDepth=1, farDepth=0;
            float depths[4]{};
            for (unsigned tap=0; tap<4; ++tap)
            {
                const unsigned dx=tap%2, dy=tap/2;
                const float weight=(dx ? x-ix : 1-(x-ix))*(dy ? y-iy : 1-(y-iy));

                const auto pixel=Pixel(face, ix+dx, iy+dy);
                // Require full interior support. Do not remove uncertain edge coverage.
                if (m_color[4*pixel+3] < 250) return false;
                const auto sample=Read(pixel);
                nearDepth=std::min(nearDepth,sample[3]); farDepth=std::max(farDepth,sample[3]);
                depth += weight*sample[3]; total += weight;
                depths[tap]=sample[3];
            }
            if (total<0.999f || farDepth-nearDepth>2.f/m_size) return false;
            const float fx=x-ix,fy=y-iy;
            const float dx=(1-fy)*(depths[1]-depths[0])+fy*(depths[3]-depths[2]);
            const float dy=(1-fx)*(depths[2]-depths[0])+fx*(depths[3]-depths[1]);
            // Same continuous bilinear depth surface as the renderer, in
            // common radius space. Shading normals do not classify geometry.
            Point geometric{};
            geometric[face/2]=face%2 ? -1.f : 1.f;
            const auto right=Right(face),up=Up(face);
            for(unsigned axis=0;axis<3;++axis) geometric[axis]+=m_size*(right[axis]*dx-up[axis]*dy);
            geometric=Unit(geometric);
            if (std::abs(geometric[face/2])<0.25f || Dot(normal,geometric)<0.95f) return false;
            const float axisDepth=(face%2 == 0 ? 1.f : -1.f)*(1-2*depth/total);
            // A quarter texel permits raster differences without merging separate shells.
            return std::abs(p[face/2]-axisDepth) <= std::max(0.001f,0.5f/m_size);
        }
        void RefreshGutter(unsigned face)
        {
            const unsigned ox=(face%3)*m_pitch, oy=(face/3)*m_pitch;
            for (unsigned y=0; y<m_pitch; ++y) for (unsigned x=0; x<m_pitch; ++x)
            {
                if (x>=2 && x<m_size+2 && y>=2 && y<m_size+2) continue;
                const unsigned sx=unsigned(std::clamp(int(x)-2,0,int(m_size)-1));
                const unsigned sy=unsigned(std::clamp(int(y)-2,0,int(m_size)-1));
                m_color[4*(size_t(oy+y)*m_width+ox+x)+3]=m_color[4*Pixel(face,sx,sy)+3];
            }
        }
        Result Build()
        {
            Result result;
            for (unsigned face=0; face<6; ++face)
                for (unsigned y=0; y<m_size; ++y) for (unsigned x=0; x<m_size; ++x)
                    result.input[face] += Opaque(Pixel(face,x,y));
            std::array<unsigned,3> axes={0,1,2};
            std::stable_sort(axes.begin(),axes.end(),[&](unsigned a,unsigned b)
            { return result.input[2*a]+result.input[2*a+1] > result.input[2*b]+result.input[2*b+1]; });
            for (unsigned i=0; i<3; ++i) { result.order[2*i]=2*axes[i]; result.order[2*i+1]=2*axes[i]+1; }
            result.kept=result.input;
            std::vector<uint8_t> duplicate(size_t(m_size)*m_size);
            // The broadest opposing pair forms the initial clamshell. Each
            // subsequent face contributes only coverage not already in that shell.
            for (unsigned index=2; index<6; ++index)
            {
                const unsigned face=result.order[index];
                std::fill(duplicate.begin(),duplicate.end(),uint8_t{0});
                for (unsigned y=0; y<m_size; ++y) for (unsigned x=0; x<m_size; ++x)
                {
                    const auto pixel=Pixel(face,x,y);
                    if (!Opaque(pixel)) continue;
                    const auto sample=Read(pixel);
                    const auto p=Position(face,x,y,sample[3]);
                    Point normal{};normal[face/2]=face%2 ? -1.f : 1.f;
                    const auto right=Right(face),up=Up(face);
                    const unsigned nx=x+1<m_size ? x+1 : x,ny=y+1<m_size ? y+1 : y;
                    const auto px=Pixel(face,nx,y),py=Pixel(face,x,ny);
                    const float dx=Read(px)[3]-sample[3],dy=Read(py)[3]-sample[3];
                    if(Opaque(px) && Opaque(py) && std::max(std::abs(dx),std::abs(dy))<=2.f/m_size)
                        for(unsigned axis=0;axis<3;++axis) normal[axis]+=m_size*(right[axis]*dx-up[axis]*dy);
                    normal=Unit(normal);
                    for (unsigned previous=0; previous<index; ++previous)
                        if (Covered(p,normal,result.order[previous]))
                        { duplicate[size_t(y)*m_size+x]=1; break; }
                }
                // Keep a one-pixel overlap collar: independently sampled captures
                // otherwise risk cracks along the seam between their contributions.
                for (unsigned y=1; y+1<m_size; ++y) for (unsigned x=1; x+1<m_size; ++x)
                {
                    bool interior=true;
                    for (int dy=-1; dy<=1; ++dy) for (int dx=-1; dx<=1; ++dx)
                        interior &= duplicate[size_t(int(y)+dy)*m_size+unsigned(int(x)+dx)] != 0;
                    if (interior)
                    { m_color[4*Pixel(face,x,y)+3]=0; ++result.removed; --result.kept[face]; }
                }
                RefreshGutter(face);
            }
            return result;
        }
    private:
        uint32_t m_size,m_pitch,m_width;
        uint8_t* m_color;
        const uint8_t* m_depth;
        float m_cutoff;
    };
}
