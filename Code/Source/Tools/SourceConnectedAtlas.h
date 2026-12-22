#pragma once
#include "ConnectedSurfaceAtlas.h"
#include "../../ThirdParty/meshoptimizer/meshoptimizer.h"
namespace BoxImpostor::SourceConnectedAtlas
{
using namespace ConnectedSurfaceAtlas;
inline Surface Build(const SourceSurfaceBake::Mesh& mesh,unsigned target,float& error,bool conform=true,float maxError=.002f,bool allowSourceBoundaries=false)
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
    // Bake-only topology conditioning. Only match unambiguous, reversed
    // boundary edges at microscopic distance; do not close real openings.
    size_t weldedEdges=0,duplicateFaces=0,flippedFaces=0;
    struct Use {unsigned face,a,b;};
    using Uses=std::map<std::pair<unsigned,unsigned>,std::vector<Use>>;
    const auto edgeUses=[&]()
    {
        Uses edges;
        for(unsigned f=0;f<source.indices.size()/3;++f)for(unsigned k=0;k<3;++k)
        {
            const unsigned a=source.indices[3*f+k],b=source.indices[3*f+(k+1)%3];
            edges[std::minmax(a,b)].push_back({f,a,b});
        }
        return edges;
    };
    if(allowSourceBoundaries)
    {
        // Remove identical, same-sided faces, retaining genuinely separate
        // opposite-facing surfaces and disconnected components.
        std::set<std::array<unsigned,3>> seen;
        std::vector<unsigned> clean;clean.reserve(source.indices.size());
        for(size_t i=0;i<source.indices.size();i+=3)
        {
            std::array<unsigned,3> tri{source.indices[i],source.indices[i+1],source.indices[i+2]};
            auto key=tri;std::rotate(key.begin(),std::min_element(key.begin(),key.end()),key.end());
            if(seen.insert(key).second)clean.insert(clean.end(),tri.begin(),tri.end());else ++duplicateFaces;
        }
        source.indices.swap(clean);
        auto edges=edgeUses();std::vector<Use> border;
        for(const auto& e:edges)if(e.second.size()==1)border.push_back(e.second.front());
        constexpr float epsilon=2e-6f;
        using Cell=std::array<int,3>;
        const auto cell=[&](Point p){return Cell{int(std::floor(p[0]/epsilon)),int(std::floor(p[1]/epsilon)),int(std::floor(p[2]/epsilon))};};
        std::map<Cell,std::vector<unsigned>> starts;
        for(unsigned i=0;i<border.size();++i)starts[cell(source.points[border[i].a])].push_back(i);
        const auto withinWeldTolerance=[&](unsigned a,unsigned b){auto d=Sub(source.points[a],source.points[b]);return Shell::Dot(d,d)<=epsilon*epsilon;};
        std::vector<int> partner(border.size(),-1);
        for(unsigned i=0;i<border.size();++i)
        {
            const auto e=border[i];auto c=cell(source.points[e.b]);
            for(int z=-1;z<=1;++z)for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x)
            {
                auto it=starts.find({c[0]+x,c[1]+y,c[2]+z});if(it==starts.end())continue;
                for(unsigned j:it->second)if(i!=j&&withinWeldTolerance(e.a,border[j].b)&&withinWeldTolerance(e.b,border[j].a))
                {if(partner[i]==-1)partner[i]=int(j);else partner[i]=-2;}
            }
        }
        std::vector<unsigned> parent(source.points.size());std::iota(parent.begin(),parent.end(),0u);
        const auto root=[&](unsigned a){while(parent[a]!=a)a=parent[a];return a;};
        const auto join=[&](unsigned a,unsigned b){a=root(a);b=root(b);if(a!=b&&withinWeldTolerance(a,b))parent[std::max(a,b)]=std::min(a,b);};
        for(unsigned i=0;i<border.size();++i)if(partner[i]>int(i)&&partner[partner[i]]==int(i))
        {
            const auto a=border[i],b=border[partner[i]];
            join(a.a,b.b);join(a.b,b.a);++weldedEdges;
        }
        if(weldedEdges)
        {
            const auto before=source.indices;
            for(auto& id:source.indices)id=root(id);
            bool safe=true;
            for(size_t i=0;i<source.indices.size();i+=3)
                if(source.indices[i]==source.indices[i+1]||source.indices[i+1]==source.indices[i+2]||source.indices[i]==source.indices[i+2])safe=false;
            // A weld cannot introduce new multi-face junctions.
            if(safe)for(const auto& e:edgeUses())if(e.second.size()>2)
            {auto old=edges.find(e.first);if(old==edges.end()||old->second.size()!=e.second.size()){safe=false;break;}}
            if(!safe){source.indices=before;weldedEdges=0;}
            else for(unsigned i=0;i<parent.size();++i)if(root(i)!=i)
            {auto& to=sourceNormals[root(i)];to.insert(to.end(),sourceNormals[i].begin(),sourceNormals[i].end());}
        }
        // Locally repair winding across ordinary manifold edges. Preserve
        // majority orientation per island, and do not propagate across junctions.
        edges=edgeUses();const unsigned nf=unsigned(source.indices.size()/3);
        std::vector<std::vector<std::pair<unsigned,bool>>> adjacent(nf);
        for(const auto& e:edges)if(e.second.size()==2)
        {
            auto a=e.second[0],b=e.second[1];const bool same=a.a==b.a;
            adjacent[a.face].push_back({b.face,same});adjacent[b.face].push_back({a.face,same});
        }
        std::vector<int> orientation(nf,-1);
        for(unsigned f=0;f<nf;++f)if(orientation[f]<0)
        {
            std::vector<unsigned> island{f};orientation[f]=0;size_t flips=0;bool consistent=true;
            for(size_t i=0;i<island.size();++i)for(auto e:adjacent[island[i]])
            {
                int wanted=orientation[island[i]]^int(e.second);
                if(orientation[e.first]<0){orientation[e.first]=wanted;flips+=wanted;island.push_back(e.first);}
                else if(orientation[e.first]!=wanted)consistent=false;
            }
            if(!consistent)continue;
            const bool invert=flips>island.size()/2;
            for(unsigned id:island)if(bool(orientation[id])!=invert)
            {std::swap(source.indices[3*id+1],source.indices[3*id+2]);++flippedFaces;}
        }
    }
    // A single global budget, with independent connectivity islands. Count
    // them for bake diagnostics and make sure no island disappears.
    std::vector<unsigned> islandParent(source.points.size());std::iota(islandParent.begin(),islandParent.end(),0u);
    const auto islandRoot=[&](unsigned a){while(islandParent[a]!=a){islandParent[a]=islandParent[islandParent[a]];a=islandParent[a];}return a;};
    for(size_t i=0;i<source.indices.size();i+=3)for(unsigned k=1;k<3;++k)
    {auto a=islandRoot(source.indices[i]),b=islandRoot(source.indices[i+k]);if(a!=b)islandParent[b]=a;}
    std::set<unsigned> islands;for(unsigned id:source.indices)islands.insert(islandRoot(id));
    const bool hasSourceNormals=std::any_of(sourceNormals.begin(),sourceNormals.end(),[](const auto& samples){return !samples.empty();});
    if(source.indices.empty())return Failed("No usable source triangles");
    std::vector<unsigned> indices(source.indices.size());
    size_t count=0;
    // Preserve the requested error first; relax only when the hard runtime budget would otherwise prevent baking.
    for(float tolerance=maxError;;tolerance=std::min(.016f,tolerance*2))
    {
        count=meshopt_simplify(indices.data(),source.indices.data(),source.indices.size(),source.points[0].data(),source.points.size(),sizeof(Point),std::min(source.indices.size(),size_t(target)*3),tolerance,meshopt_SimplifyLockBorder,&error);
        if(count/3<=8000||tolerance>=.016f)break;
    }
    indices.resize(count);if(count<3)return Failed("Surface simplification failed");
    // Preserve tiny disconnected parts if simplification removed an entire
    // island. This retains original faces rather than inventing coverage.
    std::set<unsigned> retainedIslands;for(unsigned id:indices)retainedIslands.insert(islandRoot(id));
    if(retainedIslands!=islands)for(size_t i=0;i<source.indices.size();i+=3)
        if(!retainedIslands.count(islandRoot(source.indices[i])))
            indices.insert(indices.end(),source.indices.begin()+i,source.indices.begin()+i+3);
    count=indices.size();
    if(count/3>8000)return Failed("Source exceeds 8000 triangles at the atlas error limit; use another capture layout");
    // Open boundaries can be intentional (separate opaque parts, cut edges).
    // Accept only original, unchanged directed irregular edges; reject newly
    // created holes or inconsistent winding. The simplifier locks borders.
    struct Edge{unsigned count=0;int orientation=0;};
    using EdgeMap=std::map<std::pair<unsigned,unsigned>,Edge>;
    const auto boundaries=[](const std::vector<unsigned>& triangles,EdgeMap& result)
    {
        EdgeMap edges;
        for(size_t i=0;i<triangles.size();i+=3)for(unsigned c=0;c<3;++c)
        {
            const auto a=triangles[i+c],b=triangles[i+(c+1)%3];
            auto& e=edges[std::minmax(a,b)];++e.count;e.orientation+=a<b?1:-1;
        }
        for(const auto& item:edges)
        {
            if(item.second.count==1||item.second.count%2||item.second.orientation!=0)result.insert(item);
        }
        return true;
    };
    EdgeMap originalBoundary,simplifiedBoundary;
    if(!boundaries(source.indices,originalBoundary)||!boundaries(indices,simplifiedBoundary))
        return Failed("Source atlas has inconsistent winding");
    if(!simplifiedBoundary.empty()&&!allowSourceBoundaries)
        return Failed("Source atlas has open edges; use another capture layout");
    if(originalBoundary.size()!=simplifiedBoundary.size())return Failed("Simplification changed source boundaries");
    for(const auto& item:simplifiedBoundary)
    {
        const auto prior=originalBoundary.find(item.first);
        if(prior==originalBoundary.end()||prior->second.orientation!=item.second.orientation||prior->second.count!=item.second.count)
            return Failed("Simplification changed source boundaries");
    }
    Surface s;s.sourceIslands=islands.size();s.weldedBoundaryPairs=weldedEdges;s.duplicateSourceFaces=duplicateFaces;s.correctedWindingFaces=flippedFaces;s.sourceBoundaryEdges=originalBoundary.size();
    std::map<unsigned,unsigned> vertices;std::map<std::pair<unsigned,unsigned>,unsigned> midpoints;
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
    EdgeMap edges;
    for(const auto& q:s.quads)for(unsigned c=0;c<4;++c)
    {unsigned a=q[c],b=q[(c+1)%4];if(a==b)return Failed("Degenerate atlas edge");auto& e=edges[std::minmax(a,b)];++e.count;e.orientation+=a<b?1:-1;}
    // Subdivision must preserve exactly the two half-edges of each
    // irregular source edge (including existing non-manifold junctions).
    EdgeMap expected;
    for(const auto& item:simplifiedBoundary)
    {
        unsigned a=vertices.at(item.first.first),b=vertices.at(item.first.second),m=midpoints.at(item.first);
        for(auto pair:{std::make_pair(a,m),std::make_pair(m,b)})
        {
            auto e=item.second;if(pair.first>pair.second)e.orientation=-e.orientation;
            expected[std::minmax(pair.first,pair.second)]=e;
        }
    }
    size_t irregular=0;
    for(const auto& item:edges)if(item.second.count==1||item.second.count%2||item.second.orientation!=0)
    {
        ++irregular;auto e=expected.find(item.first);
        if(e==expected.end()||e->second.count!=item.second.count||e->second.orientation!=item.second.orientation)
            return Failed("Atlas subdivision changed source boundaries");
    }
    if(irregular!=expected.size())return Failed("Atlas subdivision changed source boundaries");
    if(conform)
    {
        // Only reposition existing edge midpoints and triangle centers. Source
        // corners stay fixed, and every shared edge moves exactly once.
        std::vector<bool> fixed(s.vertices.size(),false);
        for(const auto& item:vertices)fixed[item.second]=true;
        // A boundary midpoint must stay on its original edge, especially
        // where another component has a coincident but differently split seam.
        for(const auto& item:simplifiedBoundary)fixed[midpoints.at(item.first)]=true;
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
// Bounded bake-only coverage audit using the actual captured silhouette.
// Sample at most ~64x64 per view; no runtime resources are added.
struct CoverageAudit {size_t covered=0,interior=0,interiorMisses=0,silhouetteMisses=0;};
inline CoverageAudit AuditCoverage(const Surface& surface,unsigned n,unsigned layout,const uint8_t* color,float cutoff)
{
    CoverageAudit audit;if(n<3||surface.quads.empty()||!color)return audit;
    SourceSurfaceBake::Mesh proxy;
    for(const auto& q:surface.quads)
    {
        const auto a=surface.vertices[q[0]].p,b=surface.vertices[q[1]].p,c=surface.vertices[q[2]].p,d=surface.vertices[q[3]].p;
        proxy.Add(a,b,c);proxy.Add(a,c,d);
    }
    if(!proxy.Build())return audit;
    const unsigned pitch=n+4,width=7*pitch,step=(n+63)/64;
    for(unsigned view=0;view<14;++view)if(CornerViews::ActiveSlot(view,layout))
    {
        const auto opaque=[&](unsigned x,unsigned y){size_t at=(size_t(view/7)*pitch+y+2)*width+view%7*pitch+x+2;return color[4*at+3]/255.f>=cutoff;};
        for(unsigned y=0;y<n;y+=step)for(unsigned x=0;x<n;x+=step)if(opaque(x,y))
        {
            ++audit.covered;bool inside=x>0&&y>0&&x+1<n&&y+1<n;
            if(inside)for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i)inside&=opaque(unsigned(int(x)+i),unsigned(int(y)+j));
            audit.interior+=inside;
            auto hit=SourceSurfaceBake::Ray(proxy,view,layout,2*(x+.5f)/n-1,2*(y+.5f)/n-1);
            if(!hit.valid){++audit.silhouetteMisses;audit.interiorMisses+=inside;}
        }
    }
    return audit;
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
