#pragma once
#include "SixViewShell.h"

namespace BoxImpostor::Shell
{
    using Matrix = std::array<float,16>;
    constexpr float NearAxisOffsetDegrees=6.f;
    constexpr float NearAxisFovDegrees=16.f;
    constexpr float NearAxisDistance=8.f;
    inline Point NearAxisDirection(unsigned view)
    {
        const unsigned face=(view/4)%6, offset=view%4;
        Point direction{};
        direction[face/2]=face%2==0 ? 1.f : -1.f;
        const auto tangent=offset<2 ? Right(face) : Up(face);
        const float amount=std::tan(NearAxisOffsetDegrees*3.14159265f/180.f)*(offset%2==0 ? -1.f : 1.f);
        for(unsigned axis=0;axis<3;++axis) direction[axis]+=tangent[axis]*amount;
        return Unit(direction);
    }
    inline Point Project(const Matrix& matrix, const Point& p)
    {
        float out[4]{};
        for (unsigned row=0;row<4;++row)
            out[row]=matrix[row*4]*p[0]+matrix[row*4+1]*p[1]+matrix[row*4+2]*p[2]+matrix[row*4+3];
        const float w=std::abs(out[3])>1e-8f ? out[3] : 1e-8f;
        return {out[0]/w,out[1]/w,out[2]/w};
    }
    // A sparse surface raster, not a volume: one supplemental depth per pixel
    // in each of the same six orthographic images as the primary capture.
    class PerspectiveFill
    {
    public:
        PerspectiveFill(unsigned size, uint8_t* primaryColor, const uint8_t* primaryDepth, float cutoff)
            : m_size(size),m_pitch(size+4),m_width(3*m_pitch),m_primary(size,primaryColor,primaryDepth,cutoff),
              m_cutoff(std::max(cutoff,1.f/255.f)),m_color(size_t(m_width)*2*m_pitch*4),
              m_depth(size_t(m_width)*2*m_pitch*16),m_quality(size_t(m_width)*2*m_pitch,0.f)
        {
            const std::array<float,4> empty={0,0,0,1};
            for(size_t pixel=0;pixel<m_quality.size();++pixel) std::memcpy(m_depth.data()+pixel*16,empty.data(),16);
        }
        void Add(const uint8_t* color,const uint8_t* depth,const Matrix& clipToLocal,
            const Matrix& localToClip,const Point& camera)
        {
            for(unsigned y=0;y<m_size;++y) for(unsigned x=0;x<m_size;++x)
            {
                const auto source=size_t(y)*m_size+x;
                if(color[4*source+3]/255.f<m_cutoff) continue;
                std::array<float,4> nd;std::memcpy(nd.data(),depth+16*source,16);
                if(nd[3]<0 || nd[3]>1) continue;
                const Point p=Project(clipToLocal,{2.f*(x+.5f)/m_size-1,1-2.f*(y+.5f)/m_size,1-nd[3]});
                if(std::abs(p[0])>1.001f || std::abs(p[1])>1.001f || std::abs(p[2])>1.001f) continue;
                if(!m_primary.InsideSilhouettes(p)) continue;
                const auto normal=Coverage::Normal(nd);
                const auto toCamera=Unit({camera[0]-p[0],camera[1]-p[1],camera[2]-p[2]});
                const float quality=std::abs(Dot(normal,toCamera));
                // Small off-axis captures deliberately expose grazing surfaces.
                // Their patches are still bounded by the source pixel below.
                if(quality<.05f) continue;
                for(unsigned face=0;face<6;++face)
                {
                    const unsigned axis=face/2;
                    const float sign=face%2==0 ? 1.f : -1.f;
                    if(sign*normal[axis]<.2f) continue;
                    const auto right=Right(face),up=Up(face);
                    const float tx=(Dot(p,right)*.5f+.5f)*m_size-.5f;
                    const float ty=(-Dot(p,up)*.5f+.5f)*m_size-.5f;
                    const int cx=int(std::floor(tx+.5f)),cy=int(std::floor(ty+.5f));
                    for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx)
                    {
                        const int px=cx+dx,py=cy+dy;
                        if(px<0 || py<0 || px>=int(m_size) || py>=int(m_size)) continue;
                        // Rasterize a tiny tangent-plane patch, bounded by its
                        // original perspective pixel. Never join separate depths.
                        Point q=m_primary.Position(face,unsigned(px),unsigned(py),.5f);
                        Point difference={p[0]-q[0],p[1]-q[1],p[2]-q[2]};
                        q[axis]=Dot(normal,difference)/normal[axis];
                        if(std::abs(q[axis])>1.001f) continue;
                        if(!m_primary.InsideSilhouettes(q)) continue;
                        const auto projected=Project(localToClip,q);
                        const float sx=(projected[0]*.5f+.5f)*m_size-.5f;
                        const float sy=(-projected[1]*.5f+.5f)*m_size-.5f;
                        if(std::abs(sx-x)>.85f || std::abs(sy-y)>.85f) continue;
                        if(m_primary.Covered(q,normal,face)) continue;
                        const auto target=m_primary.Pixel(face,unsigned(px),unsigned(py));
                        const float z=(1-sign*q[axis])*.5f;
                        std::array<float,4> old;std::memcpy(old.data(),m_depth.data()+16*target,16);
                        if(m_color[4*target+3] && (z>old[3]+.001f ||
                            (std::abs(z-old[3])<=.001f && quality<=m_quality[target]))) continue;
                        if(!m_color[4*target+3]) ++m_samples;
                        std::memcpy(m_color.data()+4*target,color+4*source,4);
                        const std::array<float,4> sample={normal[0]*.5f+.5f,normal[1]*.5f+.5f,normal[2]*.5f+.5f,z};
                        std::memcpy(m_depth.data()+16*target,sample.data(),16);
                        m_quality[target]=quality;
                    }
                }
            }
        }
        void Finish()
        {
            Coverage color(m_size,m_color.data(),m_depth.data(),m_cutoff);
            for(unsigned face=0;face<6;++face)
            {
                color.RefreshGutter(face);
                const unsigned ox=(face%3)*m_pitch,oy=(face/3)*m_pitch;
                for(unsigned y=0;y<m_pitch;++y) for(unsigned x=0;x<m_pitch;++x)
                {
                    if(x>=2 && x<m_size+2 && y>=2 && y<m_size+2) continue;
                    const auto source=m_primary.Pixel(face,unsigned(std::clamp(int(x)-2,0,int(m_size)-1)),
                        unsigned(std::clamp(int(y)-2,0,int(m_size)-1)));
                    const auto target=size_t(oy+y)*m_width+ox+x;
                    std::memcpy(m_color.data()+4*target,m_color.data()+4*source,4);
                    std::memcpy(m_depth.data()+16*target,m_depth.data()+16*source,16);
                }
            }
        }
        std::vector<uint8_t>& Color() { return m_color; }
        std::vector<uint8_t>& Depth() { return m_depth; }
        uint32_t Samples() const { return m_samples; }
    private:
        unsigned m_size,m_pitch,m_width;
        Coverage m_primary;
        float m_cutoff;
        std::vector<uint8_t> m_color,m_depth;
        std::vector<float> m_quality;
        uint32_t m_samples=0;
    };
}
