#pragma once
#include "MeshDistanceField.h"
#include "../../ThirdParty/meshoptimizer/meshoptimizer.h"
#include <AzCore/std/string/string.h>
#include <string>

namespace BoxImpostor
{
    inline AZ::Vector3 SurfaceCaptureRight(AZ::Vector3 outward)
    {
        const auto referenceUp=std::abs(outward.GetZ())>.99f ? AZ::Vector3::CreateAxisY() : AZ::Vector3::CreateAxisZ();
        return (-outward).Cross(referenceUp).GetNormalized();
    }
    struct SurfaceProxyResult
    {
        AZStd::string obj;
        size_t sourceTriangles=0, triangles=0, unseenTriangles=0;
    };
    inline SurfaceProxyResult BuildSurfaceProxy(const std::vector<float>& vertices,
        const std::vector<unsigned>& indices,unsigned resolution,bool rotateObj)
    {
        SurfaceProxyResult result;
        result.sourceTriangles=indices.size()/3;
        if(indices.empty() || vertices.empty() || indices.size()%3 || vertices.size()%3 || !resolution) return result;
        const size_t count=vertices.size()/3;
        for (unsigned index:indices) if (index>=count) return result;
        const size_t target=std::min(indices.size(),size_t(std::clamp(resolution*resolution,256u,32768u))*3);
        std::vector<unsigned> reduced(indices.size());
        const size_t size=meshopt_simplify(reduced.data(),indices.data(),indices.size(),vertices.data(),count,
            sizeof(float)*3,target,0.5f/resolution,meshopt_SimplifyLockBorder,nullptr);
        reduced.resize(size);
        MeshDistanceField geometry;
        const auto position=[&](unsigned id) { return AZ::Vector3::CreateFromFloat3(vertices.data()+id*3); };
        for(size_t i=0;i<indices.size();i+=3) geometry.AddTriangle(position(indices[i]),position(indices[i+1]),position(indices[i+2]));
        if(!geometry.Build()) return result;
        std::vector<unsigned> remap(count,0);
        unsigned next=1;
        for(unsigned index:reduced) if(!remap[index])
        {
            remap[index]=next++;
            auto p=position(index);
            if(rotateObj) p=AZ::Vector3(-p.GetX(),p.GetZ(),p.GetY());
            result.obj+=AZStd::string::format("v %.9g %.9g %.9g\n",p.GetX(),p.GetY(),p.GetZ());
        }
        AZStd::string faces;
        const float pitch=float(resolution+4);
        for(size_t i=0;i<reduced.size();i+=3)
        {
            const auto a=position(reduced[i]),b=position(reduced[i+1]),c=position(reduced[i+2]);
            // Triangle area can be far smaller than the engine's default
            // normalization tolerance on detailed, normalized source meshes.
            const auto normal=(b-a).Cross(c-a).GetNormalizedSafe(1e-12f);
            if(normal.GetLengthSq()<.5f) continue;
            const auto center=(a+b+c)/3.f;
            unsigned winner=0;float best=-1e10f;bool visible=false;
            for(unsigned face=0;face<6;++face)
            {
                AZ::Vector3 outward=AZ::Vector3::CreateZero();outward.SetElement(face/2,face%2==0?1.f:-1.f);
                const float facing=normal.Dot(outward);
                if(facing<=0) continue;
                const auto origin=center+outward*(2.f-center.Dot(outward));
                float depth=0;
                const bool hit=geometry.RayDepth(origin,-outward,depth);
                const bool sees=hit && std::abs(depth-(origin-center).GetLength())<=4.f/resolution;
                const float score=facing+(sees ? 2.f : 0.f);
                if(score>best) { best=score;winner=face;visible=sees; }
            }
            if(!visible) ++result.unseenTriangles;
            AZ::Vector3 outward=AZ::Vector3::CreateZero();outward.SetElement(winner/2,winner%2 ? -1.f : 1.f);
            const auto right=SurfaceCaptureRight(outward),up=right.Cross(-outward);
            for(unsigned j=0;j<3;++j)
            {
                const auto p=position(reduced[i+j]);
                const float tx=(winner%3)*pitch+2+(p.Dot(right)*.5f+.5f)*resolution;
                const float ty=(winner/3)*pitch+2+(-p.Dot(up)*.5f+.5f)*resolution;
                // OBJ uses bottom-origin texture coordinates.
                result.obj+=AZStd::string::format("vt %.9g %.9g\n",tx/(3*pitch),1-ty/(2*pitch));
            }
            const size_t uv=result.triangles*3+1;
            faces+=AZStd::string::format("f %u/%zu %u/%zu %u/%zu\n",remap[reduced[i]],uv,
                remap[reduced[i+1]],uv+1,remap[reduced[i+2]],uv+2);
            ++result.triangles;
        }
        result.obj+=faces;return result;
    }
}
