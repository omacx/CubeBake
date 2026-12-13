#pragma once
#include "ConnectedSurfaceAtlas.h"
#include "../../ThirdParty/meshoptimizer/meshoptimizer.h"
namespace BoxImpostor::SourceConnectedAtlas
{
using namespace ConnectedSurfaceAtlas;
inline Surface Build(const SourceSurfaceBake::Mesh& mesh,unsigned target,float& error,bool conform=true,float maxError=.002f)
{
    struct Source {std::vector<Point> points;std::vector<unsigned> indices;} source;
    std::map<Point,unsigned> weld;
    struct NormalSample {Point geometric,shading;};
    std::vector<std::vector<NormalSample>> sourceNormals;
    for(const auto& t:mesh.triangles)
    {
        unsigned ids[3],k=0;for(const auto& p:{t.a,t.b,t.c})
        {auto it=weld.emplace(p,unsigned(source.points.size()));if(it.second){source.points.push_back(p);sourceNormals.emplace_back();}ids[k++]=it.first->second;}
        for(unsigned c=0;c<3;++c)if(Shell::Dot(t.shading[c],t.shading[c])>.5f&&Shell::Dot(t.normal,t.normal)>.5f)sourceNormals[ids[c]].push_back({t.normal,Shell::Unit(t.shading[c])});
        if(ids[0]!=ids[1]&&ids[1]!=ids[2]&&ids[0]!=ids[2])for(unsigned id:ids)source.indices.push_back(id);
    }
    const bool hasSourceNormals=std::any_of(sourceNormals.begin(),sourceNormals.end(),[](const auto& samples){return !samples.empty();});
    if(source.indices.empty())return Failed("No usable source triangles");
    std::vector<unsigned> indices(source.indices.size());
    const size_t count=meshopt_simplify(indices.data(),source.indices.data(),source.indices.size(),source.points[0].data(),source.points.size(),sizeof(Point),std::min(source.indices.size(),size_t(target)*3),maxError,meshopt_SimplifyLockBorder,&error);
    indices.resize(count);if(count<3)return Failed("Surface simplification failed");
    if(count/3>8000)return Failed("Source exceeds 8000 triangles at the atlas error limit; use another capture layout");
    Surface s;std::map<unsigned,unsigned> vertices;std::map<std::pair<unsigned,unsigned>,unsigned> midpoints;
    std::vector<Point> normals(source.points.size());
    for(size_t i=0;i<count;i+=3)
    {
        const auto n=Cross(Sub(source.points[indices[i+1]],source.points[indices[i]]),Sub(source.points[indices[i+2]],source.points[indices[i]]));
        for(unsigned c=0;c<3;++c)normals[indices[i+c]]=Add(normals[indices[i+c]],n);
    }
    const auto get=[&](unsigned id){auto it=vertices.emplace(id,unsigned(s.vertices.size()));if(it.second)s.vertices.push_back({source.points[id],Shell::Unit(normals[id])});return it.first->second;};
    const auto mid=[&](unsigned a,unsigned b)
    {
        auto it=midpoints.emplace(std::minmax(a,b),unsigned(s.vertices.size()));if(it.second)s.vertices.push_back({Mul(Add(source.points[a],source.points[b]),.5f),Shell::Unit(Add(normals[a],normals[b]))});return it.first->second;
    };
    const auto normalFor=[&](unsigned id,Point face)
    {
        Point result=Shell::Unit(normals[id]);float best=-2;
        for(const auto& sample:sourceNormals[id])
        {
            const float score=Shell::Dot(face,sample.geometric);
            if(score>best){best=score;result=sample.shading;}
        }
        return result;
    };
    for(size_t i=0;i<count;i+=3)
    {
        const unsigned a=indices[i],b=indices[i+1],c=indices[i+2];
        const unsigned va=get(a),vb=get(b),vc=get(c),ab=mid(a,b),bc=mid(b,c),ca=mid(c,a),center=unsigned(s.vertices.size());
        s.vertices.push_back({Mul(Add(Add(source.points[a],source.points[b]),source.points[c]),1.f/3),Shell::Unit(Add(Add(normals[a],normals[b]),normals[c]))});
        s.quads.push_back({va,ab,center,ca});s.quads.push_back({vb,bc,center,ab});s.quads.push_back({vc,ca,center,bc});
        if(!hasSourceNormals)continue;
        const Point face=Shell::Unit(Cross(Sub(source.points[b],source.points[a]),Sub(source.points[c],source.points[a])));
        const Point na=normalFor(a,face),nb=normalFor(b,face),nc=normalFor(c,face);
        const Point nab=Shell::Unit(Add(na,nb)),nbc=Shell::Unit(Add(nb,nc)),nca=Shell::Unit(Add(nc,na));
        const Point ncenter=Shell::Unit(Add(Add(na,nb),nc));
        s.bakeShadingNormals.push_back({na,nab,ncenter,nca});s.bakeShadingNormals.push_back({nb,nbc,ncenter,nab});s.bakeShadingNormals.push_back({nc,nca,ncenter,nbc});
    }
    // Allow balanced non-manifold contacts already present in the source,
    // but reject open edges or inconsistent winding.
    struct Edge{unsigned count=0;int orientation=0;};std::map<std::pair<unsigned,unsigned>,Edge> edges;
    for(const auto& q:s.quads)for(unsigned c=0;c<4;++c)
    {unsigned a=q[c],b=q[(c+1)%4];if(a==b)return Failed("Degenerate atlas edge");auto& e=edges[std::minmax(a,b)];++e.count;e.orientation+=a<b?1:-1;}
    for(const auto& item:edges)if(item.second.count%2||item.second.orientation!=0)return Failed("Source atlas has open or inconsistent edges; use another capture layout");
    if(conform)
    {
        // Only reposition existing edge midpoints and triangle centers. Source
        // corners stay fixed, and every shared edge moves exactly once.
        std::vector<bool> fixed(s.vertices.size(),false);
        for(const auto& item:vertices)fixed[item.second]=true;
        std::vector<std::vector<unsigned>> incident(s.vertices.size());
        for(unsigned f=0;f<s.quads.size();++f)for(unsigned v:s.quads[f])incident[v].push_back(f);
        const auto triangleNormal=[&](const Quad& q,unsigned t)
        {return Cross(Sub(s.vertices[q[t?2:1]].p,s.vertices[q[0]].p),Sub(s.vertices[q[t?3:2]].p,s.vertices[q[0]].p));};
        for(unsigned id=0;id<s.vertices.size();++id)
        {
            if(fixed[id]||incident[id].empty())continue;
            auto& v=s.vertices[id];const Point original=v.p;
            Point normal{};float shortest=1e20f;std::vector<Point> oldNormals;
            bool smooth=true;
            for(unsigned f:incident[id])
            {
                const auto& q=s.quads[f];
                for(unsigned t=0;t<2;++t)
                {
                    const Point n=triangleNormal(q,t);
                    if(Shell::Dot(n,n)<1e-24f){smooth=false;break;}
                    const auto unit=Shell::Unit(n);
                    for(auto old:oldNormals)if(Shell::Dot(old,unit)<.82f)smooth=false;
                    oldNormals.push_back(unit);normal=Add(normal,unit);
                }
                for(unsigned k=0;k<4;++k)if(q[k]==id)
                    for(unsigned j:{(k+1)%4,(k+3)%4})
                    {auto d=Sub(s.vertices[q[j]].p,original);shortest=std::min(shortest,std::sqrt(Shell::Dot(d,d)));}
            }
            if(!smooth||Shell::Dot(normal,normal)<1e-12f)continue;
            normal=Shell::Unit(normal);
            const float limit=std::min(.006f,shortest*.18f);
            if(limit<1e-6f)continue;
            // Cast from both sides; select the nearest compatible source
            // surface, never jump across thin opposite-facing surfaces.
            SourceSurfaceBake::Hit best;float bestDistance=limit;
            for(float sign:{-1.f,1.f})
            {
                auto hit=mesh.Trace(Add(original,Mul(normal,sign*limit)),Mul(normal,-sign),2*limit);
                if(!hit.valid||Shell::Dot(hit.normal,normal)<.8f)continue;
                const float distance=std::abs(float(hit.t)-limit);
                if(distance<bestDistance){best=hit;bestDistance=distance;}
            }
            if(!best.valid||bestDistance<1e-7f)continue;
            v.p=best.position;
            // Reject flips or collapsed triangles after fitting a point.
            bool valid=true;unsigned k=0;
            for(unsigned f:incident[id])for(unsigned t=0;t<2;++t)
            {
                auto n=triangleNormal(s.quads[f],t);
                if(Shell::Dot(n,n)<1e-24f||Shell::Dot(Shell::Unit(n),oldNormals[k])<.85f)valid=false;
                ++k;
            }
            if(!valid)v.p=original;
            else ++s.conformedPositions;
        }
    }
    return s;
}
// Keep capture ownership unchanged: apply shading only after appearance assignment.
// Split vertex records only at authored normal discontinuities; their positions
// remain identical, so ray intersections and silhouette are unaffected.
inline size_t ApplySourceNormals(Surface& s)
{
    if(s.bakeShadingNormals.size()!=s.quads.size())return 0;
    const size_t original=s.vertices.size();std::vector<std::vector<unsigned>> groups(original);
    for(size_t f=0;f<s.quads.size();++f)for(unsigned c=0;c<4;++c)
    {
        unsigned id=s.quads[f][c];Point n=s.bakeShadingNormals[f][c];
        if(Shell::Dot(n,n)<.5f)n=s.vertices[id].n;
        auto& g=groups[id];unsigned selected=unsigned(-1);
        for(unsigned v:g)if(Shell::Dot(s.vertices[v].n,n)>.9999f){selected=v;break;}
        if(selected==unsigned(-1))
        {
            if(g.empty()){selected=id;s.vertices[id].n=n;}
            else{selected=unsigned(s.vertices.size());s.vertices.push_back({s.vertices[id].p,n});}
            g.push_back(selected);
        }
        s.quads[f][c]=selected;
    }
    s.bakeShadingNormals.clear();return s.vertices.size()-original;
}

}
