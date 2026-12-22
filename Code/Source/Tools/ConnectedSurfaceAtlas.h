#pragma once
#include "FusedSurfaceAtlas.h"
#include <chrono>
#include <atomic>
#include <set>
#include <fstream>

// Shared connected positions and topology, stored only in 2D texture data.
namespace BoxImpostor::ConnectedSurfaceAtlas
{
    namespace Shell=BoxImpostor::Shell;
    using namespace BoxImpostor::FusedSurfaceAtlas;
    using BoxImpostor::SourceSurfaceBake::Cross;
    struct Vertex {Point p,n;float lighting=0,visibilityA=0,visibilityB=0;};
    using Quad=std::array<unsigned,4>;
    struct Node {Point lo,hi;unsigned skip=0;int quad=-1;};
    struct Appearance {unsigned x=0,y=0,view=0;bool borrowed=true;unsigned coverage=511;};
    struct Surface
    {
        bool valid=true;const char* error="";bool foliage=false;
        std::vector<Appearance> appearance;size_t borrowedColors=0;
        std::vector<std::array<Point,4>> bakeShadingNormals;
        std::vector<Vertex> vertices;std::vector<Quad> quads;std::vector<Node> nodes;
        std::vector<float> texture;unsigned width=1024,height=0,resolution=0;
        size_t lightTransferSections=0,lightVolumeBytes=0;float lightMeanVisibility=0;
        size_t temporaryGridBytes=0,conformedPositions=0;
        size_t sourceIslands=0,weldedBoundaryPairs=0,duplicateSourceFaces=0,correctedWindingFaces=0,sourceBoundaryEdges=0;
    };
    inline Surface Failed(const char* message){Surface s;s.valid=false;s.error=message;return s;}
    inline bool ValidateTopology(const Surface& s)
    {
        std::map<std::pair<unsigned,unsigned>,unsigned> edges;
        std::map<std::pair<unsigned,unsigned>,int> orientation;
        for(const auto& q:s.quads)for(unsigned i=0;i<4;++i)
        {
            const auto a=q[i],b=q[(i+1)%4];if(a==b)return false;
            ++edges[std::minmax(a,b)];orientation[std::minmax(a,b)]+=a<b?1:-1;
        }
        for(const auto& e:edges)
        {if(e.second!=2||orientation[e.first]!=0)return false;}
        return !edges.empty();
    }
    inline bool AssignAppearance(Surface& s,unsigned n,unsigned layout,const uint8_t* color,const uint8_t* depth,float cutoff,bool coherent=false)
    {
        struct Sample {Point p;unsigned view,x,y;};
        std::vector<Sample> samples;
        const unsigned pitch=n+4,width=7*pitch;
        const auto index=[&](unsigned view,unsigned x,unsigned y)
        {return (size_t(view/7)*pitch+y+2)*width+(view%7)*pitch+x+2;};
        for(unsigned view=0;view<14;++view)for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x)
        {
            if(!CornerViews::ActiveSlot(view,layout))continue;
            const size_t at=index(view,x,y);if(color[4*at+3]/255.f<cutoff)continue;
            float d;std::memcpy(&d,depth+16*at+12,4);if(!std::isfinite(d)||d<0||d>1)continue;
            samples.push_back({CornerViews::Position(view,(x+.5f)*2/n-1,1-(y+.5f)*2/n,d,layout),view,x,y});
        }
        if(samples.empty()){s.error="No usable captured color samples";return false;}
        s.appearance.clear();s.appearance.reserve(s.quads.size());s.borrowedColors=0;
        std::vector<std::array<float,14>> scores;
        if(coherent)scores.resize(s.quads.size());
        for(const auto& quad:s.quads)
        {
            auto* quality=coherent?&scores[s.appearance.size()]:nullptr;
            Point center{},normal{};for(unsigned id:quad)
            {center=Add(center,Mul(s.vertices[id].p,.25f));normal=Add(normal,s.vertices[id].n);}
            if(Shell::Dot(normal,normal)<1e-20f){s.error="Connected section has an undefined normal";return false;}
            normal=Shell::Unit(normal);Appearance owner;float best=coherent?0.f:.2f;
            for(unsigned view=0;view<14;++view)
            {
                if(!CornerViews::ActiveSlot(view,layout))continue;
                float score=Shell::Dot(normal,CornerViews::Direction(view,layout));if(score<.2f||(!coherent&&score<=best))continue;
                if(!FusedSurfaceAtlas::Supported(center,normal,view,n,layout,color,depth,cutoff))continue;
                const float u=Shell::Dot(center,CornerViews::Right(view,layout))*.5f+.5f;
                const float v=-Shell::Dot(center,CornerViews::Up(view,layout))*.5f+.5f;
                const int x=int(std::floor(u*n)),y=int(std::floor(v*n));
                if(x<0||y<0||x>=int(n)||y>=int(n))continue;
                if(coherent)
                {
                    // Prefer projections supported across the section, not
                    // just at its center. A neighbor may only select a view
                    // which passed this section's own depth test.
                    unsigned support=0;
                    for(unsigned id:quad)
                    {
                        const auto p=Add(Mul(center,.35f),Mul(s.vertices[id].p,.65f));
                        support+=FusedSurfaceAtlas::Supported(p,normal,view,n,layout,color,depth,cutoff);
                    }
                    score*=.7f+.075f*support;
                    (*quality)[view]=score;
                }
                if(score>best){owner={unsigned(x),unsigned(y),view,false};best=score;}
            }
            if(owner.borrowed)
            {
                float nearest=1e20f;
                for(const auto& sample:samples)
                {
                    const auto delta=Sub(center,sample.p);const float distance=Shell::Dot(delta,delta);
                    if(distance<nearest){nearest=distance;owner={sample.x,sample.y,sample.view,true};}
                }
                ++s.borrowedColors;
            }
            s.appearance.push_back(owner);
        }
        if(coherent)
        {
            std::map<std::pair<unsigned,unsigned>,unsigned> edgeOwner;
            std::vector<std::vector<unsigned>> neighbors(s.quads.size());
            for(unsigned f=0;f<s.quads.size();++f)for(unsigned c=0;c<4;++c)
            {
                const auto& q=s.quads[f];auto edge=std::minmax(q[c],q[(c+1)%4]);
                auto entry=edgeOwner.emplace(edge,f);
                if(!entry.second){neighbors[f].push_back(entry.first->second);neighbors[entry.first->second].push_back(f);}
            }
            for(unsigned pass=0;pass<3;++pass)
            {
                // Deterministic in-place relaxation. Favor a coherent owner
                // only when the alternative is nearly as well supported.
                for(unsigned f=0;f<s.quads.size();++f)
                {
                    auto& owner=s.appearance[f];if(owner.borrowed)continue;
                    const auto current=owner.view;
                    const auto quality=[&](unsigned view)
                    {
                        if(scores[f][view]<scores[f][current]-.12f||scores[f][view]<=0)return -1.f;
                        unsigned votes=0;for(unsigned g:neighbors[f])votes+=!s.appearance[g].borrowed&&s.appearance[g].view==view;
                        return scores[f][view]+.035f*votes;
                    };
                    float best=quality(current);unsigned chosen=current;
                    for(unsigned v=0;v<14;++v){float q=quality(v);if(q>best+1e-6f){best=q;chosen=v;}}
                    if(chosen==current)continue;
                    Point center{};for(unsigned v:s.quads[f])center=Add(center,Mul(s.vertices[v].p,.25f));
                    owner={unsigned((Shell::Dot(center,CornerViews::Right(chosen,layout))*.5f+.5f)*n),
                        unsigned((-Shell::Dot(center,CornerViews::Up(chosen,layout))*.5f+.5f)*n),chosen,false};
                }
            }
        }
        return true;
    }
    inline float Half(float v)
    {
        if(v==0)return v;int exponent;std::frexp(std::abs(v),&exponent);
        const double step=std::ldexp(1.0,std::max(exponent-11,-24));
        return float(std::round(v/step)*step);
    }
    inline bool Pack(Surface& s,bool optimized=true,bool tighterBounds=false)
    {
        if(!s.valid||s.quads.empty())return false;
        s.nodes.clear();s.texture.clear();
        std::vector<unsigned> order(s.quads.size());std::iota(order.begin(),order.end(),0u);
        // Binned surface-area heuristic: favor branches with small spatial
        // overlap while retaining exactly the same node/vertex/face records.
        struct Bounds {Point lo{1e20f,1e20f,1e20f},hi{-1e20f,-1e20f,-1e20f};unsigned count=0;};
        std::vector<Bounds> section(s.quads.size());
        std::vector<Point> centers(s.quads.size());
        const auto grow=[](Bounds& a,const Bounds& b)
        {if(!b.count)return;for(unsigned i=0;i<3;++i){a.lo[i]=std::min(a.lo[i],b.lo[i]);a.hi[i]=std::max(a.hi[i],b.hi[i]);}a.count+=b.count;};
        const auto area=[](const Bounds& b)
        {if(!b.count)return 0.f;const auto e=Sub(b.hi,b.lo);return e[0]*e[1]+e[1]*e[2]+e[2]*e[0];};
        if(optimized)for(unsigned i=0;i<s.quads.size();++i)
        {
            auto& b=section[i];b.count=1;
            for(unsigned v:s.quads[i])for(unsigned a=0;a<3;++a)
            {const auto p=s.vertices[v].p[a];const float pad=tighterBounds?.00001f:.002f;b.lo[a]=std::min(b.lo[a],p-pad);b.hi[a]=std::max(b.hi[a],p+pad);}
            centers[i]=Mul(Add(b.lo,b.hi),.5f);
        }
        bool useOptimized=false;
        const auto build=[&](auto&& self,unsigned begin,unsigned end)->unsigned
        {
            Node node;node.lo={1e20f,1e20f,1e20f};node.hi={-1e20f,-1e20f,-1e20f};
            if(useOptimized)
            {
                Bounds b;for(unsigned i=begin;i<end;++i)grow(b,section[order[i]]);node.lo=b.lo;node.hi=b.hi;
            }
            else for(unsigned i=begin;i<end;++i)for(unsigned v:s.quads[order[i]])for(unsigned a=0;a<3;++a)
            {node.lo[a]=std::min(node.lo[a],s.vertices[v].p[a]-.002f);node.hi[a]=std::max(node.hi[a],s.vertices[v].p[a]+.002f);}
            const unsigned id=unsigned(s.nodes.size());s.nodes.push_back(node);
            if(end-begin==1)s.nodes[id].quad=int(order[begin]);
            else
            {
                unsigned axis=0;for(unsigned a=1;a<3;++a)if(node.hi[a]-node.lo[a]>node.hi[axis]-node.lo[axis])axis=a;
                const auto center=[&](unsigned q){float c=0;for(unsigned v:s.quads[q])c+=s.vertices[v].p[axis];return c;};
                unsigned mid=(begin+end)/2;bool splitChosen=false;
                if(useOptimized&&end-begin>=4)
                {
                    constexpr unsigned bins=12;Point lo{1e20f,1e20f,1e20f},hi{-1e20f,-1e20f,-1e20f};
                    for(unsigned i=begin;i<end;++i)for(unsigned a=0;a<3;++a)
                    {const float c=centers[order[i]][a];lo[a]=std::min(lo[a],c);hi[a]=std::max(hi[a],c);}
                    unsigned bestAxis=0,bestBin=0;float best=1e30f;
                    const unsigned minSide=std::max(1u,(end-begin)/8);
                    const auto bin=[&](unsigned id,unsigned a){return std::min(bins-1,unsigned((centers[id][a]-lo[a])*bins/std::max(hi[a]-lo[a],1e-9f)));};
                    for(unsigned a=0;a<3;++a)
                    {
                        if(hi[a]-lo[a]<1e-8f)continue;
                        std::array<Bounds,bins> bucket{},prefix{},suffix{};
                        for(unsigned i=begin;i<end;++i)grow(bucket[bin(order[i],a)],section[order[i]]);
                        Bounds b;for(unsigned j=0;j<bins;++j){grow(b,bucket[j]);prefix[j]=b;}
                        b={};for(unsigned j=bins;j-->0;){grow(b,bucket[j]);suffix[j]=b;}
                        for(unsigned j=0;j+1<bins;++j)
                        {
                            const auto& l=prefix[j];const auto& r=suffix[j+1];if(l.count<minSide||r.count<minSide)continue;
                            const float cost=area(l)*l.count+area(r)*r.count;
                            if(cost<best){best=cost;bestAxis=a;bestBin=j;splitChosen=true;}
                        }
                    }
                    if(splitChosen)
                    {
                        auto it=std::partition(order.begin()+begin,order.begin()+end,[&](unsigned id){return bin(id,bestAxis)<=bestBin;});
                        mid=unsigned(it-order.begin());splitChosen=mid>begin&&mid<end;
                    }
                }
                if(!splitChosen)
                {
                    mid=(begin+end)/2;
                    std::nth_element(order.begin()+begin,order.begin()+mid,order.begin()+end,[&](unsigned a,unsigned b){return center(a)<center(b);});
                }
                self(self,begin,mid);self(self,mid,end);
            }
            s.nodes[id].skip=unsigned(s.nodes.size());return id;
        };
        // Preserve the original median traversal's tie order at coincident
        // hits; store its leaf priority in previously unused FP16 lanes.
        std::vector<unsigned> priorities(s.quads.size(),0);
        if(optimized)
        {
            build(build,0,unsigned(order.size()));unsigned rank=0;
            for(const auto& node:s.nodes)if(node.quad>=0)priorities[unsigned(node.quad)]=rank++;
            s.nodes.clear();std::iota(order.begin(),order.end(),0u);useOptimized=true;
        }
        build(build,0,unsigned(order.size()));
        if(s.nodes.size()>=(1u<<20)||s.vertices.size()>=(1u<<20))return false;
        const unsigned vertexBase=2+3*unsigned(s.nodes.size()),faceBase=vertexBase+3*unsigned(s.vertices.size());
        const size_t texels=faceBase+3*s.quads.size();
        while((texels+s.width-1)/s.width>4096)s.width*=2;
        s.height=unsigned((texels+s.width-1)/s.width);s.texture.assign(size_t(s.width)*s.height*4,0);
        const auto split=[](unsigned v){return std::array<float,2>{float(v%1024),float(v/1024)};};
        const auto nodeCount=split(unsigned(s.nodes.size())),vertexCount=split(unsigned(s.vertices.size()));
        s.texture[0]=124;s.texture[1]=s.foliage?4:2;s.texture[2]=nodeCount[0];s.texture[3]=nodeCount[1];
        const auto faceCount=split(unsigned(s.quads.size()));
        s.texture[4]=vertexCount[0];s.texture[5]=vertexCount[1];s.texture[6]=faceCount[0];s.texture[7]=faceCount[1];
        // Quantize tighter bounds outward explicitly instead of inflating
        // every leaf by several FP16 intervals. Vertex residual error is
        // covered by the 1e-5 bake margin above.
        const auto outwardHalf=[](float v,bool high)
        {
            float q=Half(v);
            if(high?q<v:q>v)
            {
                int exponent=0;std::frexp(std::abs(v),&exponent);
                const float step=std::ldexp(1.f,std::max(exponent-11,-24));
                q=Half(v+(high?step:-step));
            }
            return q;
        };
        for(unsigned i=0;i<s.nodes.size();++i)
        {
            float* p=s.texture.data()+(2+size_t(i)*3)*4;const auto& node=s.nodes[i];const auto skip=split(node.skip);
            for(unsigned a=0;a<3;++a){p[a]=tighterBounds&&optimized?outwardHalf(node.lo[a],false):node.lo[a];p[4+a]=tighterBounds&&optimized?outwardHalf(node.hi[a],true):node.hi[a];}
            p[3]=skip[0];p[7]=skip[1];
            if(node.quad>=0){const auto q=split(unsigned(node.quad));p[8]=q[0];p[9]=q[1];const auto priority=split(priorities[unsigned(node.quad)]);p[10]=priority[0];p[11]=1+priority[1];}
        }
        for(unsigned i=0;i<s.vertices.size();++i)
        {
            float* p=s.texture.data()+(vertexBase+size_t(i)*3)*4;
            for(unsigned a=0;a<3;++a)
            {p[a]=std::floor(s.vertices[i].p[a]*512)/512;p[4+a]=(s.vertices[i].p[a]-p[a])*512;p[8+a]=s.vertices[i].n[a];}
            p[11]=s.vertices[i].lighting;p[3]=s.vertices[i].visibilityA;p[7]=s.vertices[i].visibilityB;
        }
        for(unsigned i=0;i<s.quads.size();++i)for(unsigned c=0;c<4;++c)
        {
            const auto v=split(s.quads[i][c]);s.texture[(faceBase+size_t(i)*3)*4+c]=v[0];s.texture[(faceBase+size_t(i)*3+1)*4+c]=v[1];
        }
        for(unsigned i=0;i<s.appearance.size();++i)
        {
            float* p=s.texture.data()+(faceBase+size_t(i)*3+2)*4;
            p[0]=float(s.appearance[i].x);p[1]=float(s.appearance[i].y);p[2]=float(s.appearance[i].view);p[3]=s.foliage?float(s.appearance[i].coverage):(s.appearance[i].borrowed?1.f:0.f);
        }
        for(float& value:s.texture)value=Half(value);
        return true;
    }
    struct Hit {bool valid=false;float distance=1e20f;Point normal{};unsigned work=0,face=0;};
    inline bool Triangle(Point o,Point d,Point a,Point b,Point c,float& distance,float& u,float& v)
    {
        // Ray-aligned edge functions: neighboring cells evaluate their shared
        // edge using identical arithmetic, with the opposite sign. Independent
        // barycentric epsilon tests can still crack after position quantization.
        a=Sub(a,o);b=Sub(b,o);c=Sub(c,o);
        unsigned z=0;for(unsigned i=1;i<3;++i)if(std::abs(d[i])>std::abs(d[z]))z=i;
        if(d[z]==0)return false;
        unsigned x=(z+1)%3,y=(x+1)%3;if(d[z]<0)std::swap(x,y);
        const float sx=d[x]/d[z],sy=d[y]/d[z],sz=1/d[z];
        const float ax=a[x]-sx*a[z],ay=a[y]-sy*a[z];
        const float bx=b[x]-sx*b[z],by=b[y]-sy*b[z];
        const float cx=c[x]-sx*c[z],cy=c[y]-sy*c[z];
        const float wa=cx*by-cy*bx,wb=ax*cy-ay*cx,wc=bx*ay-by*ax;
        if((wa<0||wb<0||wc<0)&&(wa>0||wb>0||wc>0))return false;
        const float determinant=wa+wb+wc;if(determinant==0)return false;
        distance=(wa*a[z]*sz+wb*b[z]*sz+wc*c[z]*sz)/determinant;
        u=wb/determinant;v=wc/determinant;return distance>=0;
    }
    // Deliberately reads ONLY exported texels, never the construction arrays.
    inline Hit TraceTexture(const Surface& s,Point o,Point d)
    {
        Hit hit;
        const auto record=[&](unsigned i,unsigned lane){return s.texture[size_t(i)*4+lane];};
        const auto address=[](float lo,float hi){return unsigned(lo+.5f)+1024*unsigned(hi+.5f);};
        const unsigned count=address(record(0,2),record(0,3)),vertices=address(record(1,0),record(1,1));
        const unsigned vertexBase=2+3*count,faceBase=vertexBase+3*vertices;
        const auto readVertex=[&](unsigned id)
        {
            Vertex v;for(unsigned a=0;a<3;++a)
            {v.p[a]=record(vertexBase+id*3,a)+record(vertexBase+id*3+1,a)/512;v.n[a]=record(vertexBase+id*3+2,a);}
            return v;
        };
        unsigned cursor=0,selectedPriority=unsigned(-1);
        while(cursor<count)
        {
            ++hit.work;if(hit.work>count)return {};
            const unsigned base=2+cursor*3,skip=address(record(base,3),record(base+1,3));
            if(skip<=cursor||skip>count)return {};
            Point lo,hi;for(unsigned a=0;a<3;++a){lo[a]=record(base,a);hi[a]=record(base+1,a);}
            if(!BoxHit(o,d,lo,hi,0,hit.distance)){cursor=skip;continue;}
            if(record(base+2,3)<.5f){++cursor;continue;}
            const unsigned face=address(record(base+2,0),record(base+2,1)),priority=address(record(base+2,2),record(base+2,3)-1);Vertex v[4];
            for(unsigned c=0;c<4;++c)v[c]=readVertex(address(record(faceBase+face*3,c),record(faceBase+face*3+1,c)));
            for(unsigned tri=0;tri<2;++tri)
            {
                const unsigned b=tri?2:1,c=tri?3:2;float t,u,w;
                if(Triangle(o,d,v[0].p,v[b].p,v[c].p,t,u,w)&&(t<hit.distance||(t==hit.distance&&priority<selectedPriority)))
                {
                    if(s.foliage||record(0,1)>=4)
                    {
                        const float x=tri?u:u+w,y=tri?u+w:w;
                        const unsigned cell=std::min(2u,unsigned(std::max(0.f,x)*3))+3*std::min(2u,unsigned(std::max(0.f,y)*3));
                        if((unsigned(record(faceBase+face*3+2,3)+.5f)&(1u<<cell))==0)continue;
                    }
                    selectedPriority=priority;hit.valid=true;hit.distance=t;hit.face=face;
                    hit.normal=Shell::Unit(Add(Mul(v[0].n,1-u-w),Add(Mul(v[b].n,u),Mul(v[c].n,w))));
                }
            }
            cursor=skip;
        }
        return hit;
    }
}

