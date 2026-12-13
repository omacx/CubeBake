#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace BoxImpostor::Math
{
    struct Vec3 { float x, y, z; };
    inline Vec3 Normalize(Vec3 v)
    {
        const float length = std::sqrt(v.x*v.x + v.y*v.y + v.z*v.z);
        return length > 1e-8f ? Vec3{v.x/length, v.y/length, v.z/length} : Vec3{0,0,1};
    }
    inline float Sign(float v) { return v < 0 ? -1.f : 1.f; }
    // Endpoint grid, Z-up, upper hemisphere uses a rotated octahedral diamond.
    inline Vec3 Decode(float u, float v, bool hemisphere)
    {
        float x=2*u-1, y=2*v-1;
        if (hemisphere) { const float old=x; x=(old+y)*0.5f; y=(y-old)*0.5f; }
        Vec3 n{x,y,1-std::abs(x)-std::abs(y)};
        if (!hemisphere && n.z < 0)
        { n.x=(1-std::abs(y))*Sign(x); n.y=(1-std::abs(x))*Sign(y); }
        return Normalize(n);
    }
    inline std::array<float,2> Encode(Vec3 n, bool hemisphere)
    {
        n=Normalize(n);
        if (hemisphere) n.z=std::max(0.f,n.z);
        const float divisor=std::abs(n.x)+std::abs(n.y)+std::abs(n.z);
        float x=n.x/divisor, y=n.y/divisor;
        if (!hemisphere && n.z<0) { const float old=x; x=(1-std::abs(y))*Sign(old); y=(1-std::abs(old))*Sign(y); }
        if (hemisphere) { const float old=x; x=old-y; y=old+y; }
        return {(x+1)*0.5f,(y+1)*0.5f};
    }
    struct Neighbors { std::array<uint32_t,3> frames; std::array<float,3> weights; };
    inline Neighbors Select(Vec3 direction, uint32_t grid, bool hemisphere)
    {
        grid=std::max(2u,grid);
        const auto uv=Encode(direction,hemisphere);
        const float x=std::clamp(uv[0],0.f,1.f)*(grid-1), y=std::clamp(uv[1],0.f,1.f)*(grid-1);
        const uint32_t ix=std::min(uint32_t(x),grid-2), iy=std::min(uint32_t(y),grid-2);
        const float fx=x-ix, fy=y-iy;
        const uint32_t a=iy*grid+ix;
        if (fx+fy<=1) return {{a,a+1,a+grid},{1-fx-fy,fx,fy}};
        return {{a+grid+1,a+grid,a+1},{fx+fy-1,1-fx,1-fy}};
    }
    inline Vec3 SixDirection(uint32_t face)
    {
        constexpr Vec3 directions[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        return directions[face%6];
    }
    inline bool UseSceneShadow(bool current,float distance,float limit)
    {
        if(!(limit>0.f))return true;
        return distance <= limit*(current?1.05f:.95f);
    }
    inline bool UseProxy(bool current, float coverage, float threshold, float hysteresis)
    {
        if (!std::isfinite(coverage) || coverage<0) return false;
        hysteresis=std::clamp(hysteresis,0.f,0.95f);
        return current ? coverage<threshold*(1+hysteresis) : coverage<threshold*(1-hysteresis);
    }
    enum class DepthEvidence { Unknown, Outside, Inside };

    inline float SlicePosition(uint32_t index, uint32_t count, float depth)
    {
        return 1.f - 2.f * (index + depth) / count;
    }

    inline float SliceCenter(uint32_t index, uint32_t count) { return SlicePosition(index, count, 0.5f); }

    inline uint32_t CapturedSlabCount(uint32_t resolution, bool midpoint)
    {
        // Odd resolutions share the center slab to keep the grid aligned.
        return midpoint ? (resolution + 1) / 2 : resolution;
    }

    inline float SplatWeight(float distanceSquared, float normalOffset)
    {
        const float normalSquared = normalOffset * normalOffset;
        const float tangentSquared = std::max(0.f, distanceSquared - normalSquared);
        const float exponent = tangentSquared / (0.60f * 0.60f) + normalSquared / (0.38f * 0.38f);
        return exponent <= 9.f ? std::exp(-0.5f * exponent) : 0.f;
    }

    inline DepthEvidence ClassifyCapturedDepth(float offsetTowardCamera, float normalFacing,
        float pixelWidth, float voxelWidth)
    {
        if (!(normalFacing >= 0.5f))
            return DepthEvidence::Unknown;
        if (offsetTowardCamera > pixelWidth)
            return DepthEvidence::Outside;
        // Only infer occupancy immediately behind the visible surface.
        if (offsetTowardCamera < -pixelWidth && offsetTowardCamera >= -voxelWidth)
            return DepthEvidence::Inside;
        return DepthEvidence::Unknown;
    }
}
