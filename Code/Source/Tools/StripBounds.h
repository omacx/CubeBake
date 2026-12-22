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
    // Oriented boxes are fitted to slices of the actual surface. Each piece
    // is clipped at bake time, so the runtime projection stays conservative
    // when the camera moves between the baked orientations.
    inline constexpr unsigned AngleCount = 26;
    using PackedAngleBounds = std::array<unsigned, 16>;

    inline Shell::Point Cross(const Shell::Point& a, const Shell::Point& b)
    {
        return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
    }

    inline std::array<Shell::Point, 3> AngleFrame(unsigned angle)
    {
        const unsigned code = angle >= 13 ? angle + 1 : angle;
        const auto outward = Shell::Unit(Shell::Point{float(code%3)-1, float(code/3%3)-1, float(code/9)-1});
        const Shell::Point ref = std::abs(outward[2]) > .99f ? Shell::Point{0,1,0} : Shell::Point{0,0,1};
        const auto right = Shell::Unit(Cross(ref, outward));
        return {right, Cross(outward, right), outward};
    }

    template<class Surface>
    std::array<PackedAngleBounds, AngleCount> FromViewingAngles(const Surface& surface)
    {
        std::array<PackedAngleBounds, AngleCount> result{};
        for (unsigned angle = 0; angle < AngleCount; ++angle)
        {
            const auto frame = AngleFrame(angle);
            std::array<Band,8> bands{};
            const auto add = [](Band& band, const Shell::Point& point)
            {
                if (!band.valid) { band.low = band.high = point; band.valid = true; }
                for (unsigned axis = 0; axis < 3; ++axis)
                {
                    band.low[axis] = std::min(band.low[axis], point[axis]);
                    band.high[axis] = std::max(band.high[axis], point[axis]);
                }
            };
            float minY=1e20f,maxY=-1e20f;
            for (const auto& vertex : surface.vertices)
            {
                const float y = Shell::Dot(vertex.p, frame[1]);
                minY=std::min(minY,y);
                maxY=std::max(maxY,y);
            }
            const float bandHeight=std::max((maxY-minY)/8.f,.0001f);
            const auto slot = [=](float y) { return unsigned(std::clamp(int((y-minY)/bandHeight),0,7)); };
            const auto addFace = [&](const std::array<Shell::Point,4>& points)
            {
                const auto [first,last] = std::minmax_element(points.begin(), points.end(),
                    [](const auto& a, const auto& b) { return a[1] < b[1]; });
                const float lowY = (*first)[1], highY = (*last)[1];
                for (unsigned band = slot(lowY); band <= slot(highY); ++band)
                {
                    const float bottom = band == 0 ? lowY : minY+band*bandHeight;
                    const float top = band == 7 ? highY : minY+(band+1)*bandHeight;
                    for (const auto& p : points)
                        if (p[1] >= bottom && p[1] <= top) add(bands[band], p);

                    // Include the diagonal shared by both solid triangles.
                    constexpr unsigned edges[][2] = {{0,1},{1,2},{2,3},{3,0},{0,2}};
                    for (const auto& edge : edges)
                    {
                        const auto& a = points[edge[0]];
                        const auto& b = points[edge[1]];
                        for (const float y : {bottom,top})
                        {
                            if (std::min(a[1],b[1]) < y && y < std::max(a[1],b[1]))
                            {
                                const float t = (y-a[1])/(b[1]-a[1]);
                                add(bands[band], {a[0]+(b[0]-a[0])*t,y,a[2]+(b[2]-a[2])*t});
                            }
                        }
                    }
                }
            };
            for (size_t face = 0; face < surface.quads.size(); ++face)
            {
                const auto& quad = surface.quads[face];
                std::array<Shell::Point,4> points;
                for (unsigned i = 0; i < points.size(); ++i)
                    for (unsigned k = 0; k < 3; ++k)
                        points[i][k] = Shell::Dot(surface.vertices[quad[i]].p, frame[k]);

                if (!surface.foliage)
                {
                    addFace(points);
                    continue;
                }

                // Match the foliage ray test: only occupied cells of the
                // implicit parallelogram can produce a visible hit.
                const unsigned coverage = surface.appearance[face].coverage;
                for (unsigned cell = 0; cell < 9; ++cell)
                {
                    if (!(coverage & (1u << cell))) continue;
                    std::array<Shell::Point,4> region;
                    constexpr unsigned cornerX[] = {0,1,1,0};
                    constexpr unsigned cornerY[] = {0,0,1,1};
                    for (unsigned i = 0; i < region.size(); ++i)
                    {
                        const float u = float(cell%3+cornerX[i])/3;
                        const float v = float(cell/3+cornerY[i])/3;
                        for (unsigned axis = 0; axis < 3; ++axis)
                            region[i][axis] = points[0][axis] +
                                (points[1][axis]-points[0][axis])*u +
                                (points[3][axis]-points[0][axis])*v;
                    }
                    addFace(region);
                }
            }
            auto& packed = result[angle];
            for (unsigned band = 0; band < 8; ++band)
            {
                if (!bands[band].valid)
                {
                    packed[2*band] = 0xffffff;
                    continue;
                }
                for (unsigned axis = 0; axis < 3; ++axis)
                {
                    const float lo = bands[band].low[axis]-.003f;
                    const float hi = bands[band].high[axis]+.003f;
                    if (!(lo >= -2 && hi <= 2))
                        return {}; // Leave the original bounds active for this bake.
                    const auto minCode = unsigned(std::floor((lo+2)*63.75f));
                    const auto maxCode = unsigned(std::ceil((hi+2)*63.75f));
                    packed[2*band] |= minCode << (8*axis);
                    packed[2*band+1] |= maxCode << (8*axis);
                }
            }
        }
        return result;
    }

    // Six face slots use the same eight horizontal bands as the proxy mesh.
    // The range is rounded outward and includes the bilinear footprint and
    // gutter. All nonzero alpha contributes, even below the current cutoff.
    using FarFaceStrips = std::array<unsigned, 4>;
    inline FarFaceStrips FarFace(const uint8_t* atlas, unsigned tileSize, unsigned face)
    {
        const unsigned pitch = tileSize + 4;
        const unsigned slot = 8 + face;
        std::array<unsigned, 8> left, right{};
        left.fill(63);
        for (unsigned y = 0; y < pitch; ++y)
        {
            const int row = int(y) - 2;
            for (unsigned x = 0; x < pitch; ++x)
            {
                if (!atlas[4 * (size_t(slot / 7 * pitch + y) * (7 * pitch) + slot % 7 * pitch + x) + 3])
                    continue;
                const int column = int(x) - 2;
                const unsigned low = unsigned(std::clamp(column - 2, 0, int(tileSize))) * 63;
                const unsigned high = unsigned(std::clamp(column + 3, 0, int(tileSize))) * 63;
                for (unsigned band = 0; band < 8; ++band)
                {
                    const int top = int((7 - band) * tileSize);
                    if ((row + 3) * 8 <= top || (row - 2) * 8 >= top + int(tileSize))
                        continue;
                    left[band] = std::min(left[band], low / tileSize);
                    right[band] = std::max(right[band], (high + tileSize - 1) / tileSize);
                }
            }
        }
        FarFaceStrips packed{};
        for (unsigned band = 0; band < 8; ++band)
            packed[band / 2] |= (left[band] | (right[band] << 6)) << (12 * (band % 2));
        // The +1 distinguishes baked data from an older material's default.
        for (unsigned& pair : packed)
            ++pair;
        return packed;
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
    // Project an object-space AABB onto the billboard plane. Its projected hull
    // encloses all perspective rays without assuming that captured depth is flat.
    inline std::array<float,4> Project(const Band& b,const Shell::Point& right,const Shell::Point& up,const Shell::Point& direction,float distance,bool orthographic)
    {
        Shell::Point c,e;for(unsigned a=0;a<3;++a) { c[a]=(b.low[a]+b.high[a])*.5f;e[a]=(b.high[a]-b.low[a])*.5f; }
        const auto radius=[&](const Shell::Point& axis) { return std::abs(axis[0])*e[0]+std::abs(axis[1])*e[1]+std::abs(axis[2])*e[2]; };
        const float z=Shell::Dot(c,direction),zr=radius(direction);
        if(!orthographic && distance<=z+zr+1e-4f) return {-1,-1,1,1};
        if(orthographic)
        {
            const float x=Shell::Dot(c,right),y=Shell::Dot(c,up),rx=radius(right),ry=radius(up);
            return {x-rx,y-ry,x+rx,y+ry};
        }
        std::array<float,4> result{1e20f,1e20f,-1e20f,-1e20f};
        for(unsigned corner=0;corner<8;++corner)
        {
            Shell::Point p;
            for(unsigned axis=0;axis<3;++axis)
                p[axis]=corner&(1u<<axis)?b.high[axis]:b.low[axis];
            const float scale=distance/(distance-Shell::Dot(p,direction));
            const float x=Shell::Dot(p,right)*scale,y=Shell::Dot(p,up)*scale;
            result={std::min(result[0],x),std::min(result[1],y),std::max(result[2],x),std::max(result[3],y)};
        }
        return result;
    }
}

