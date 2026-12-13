#pragma once
#include "CaptureOwnership.h"
#include <numeric>
#include <limits>
namespace BoxImpostor::SourceSurfaceBake
{
    using Shell::Point;
    inline Point Sub(Point a,Point b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
    inline Point Cross(Point a,Point b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
    struct Hit {bool valid=false;unsigned triangle=0;double u=0,v=0,t=0;Point position{},normal{};};
    class Mesh
    {
    public:
        struct Triangle {Point a,b,c,normal;std::array<Point,3> shading{};};
        std::vector<Triangle> triangles;
        void Add(Point a,Point b,Point c,bool preserveTopology=false)
        {
            const auto cross=Cross(Sub(b,a),Sub(c,a));
            if(preserveTopology||Shell::Dot(cross,cross)>1e-20f)triangles.push_back({a,b,c,Shell::Dot(cross,cross)>1e-20f?Shell::Unit(cross):Point{0,0,0}});
        }
        bool Build()
        {
            if(triangles.empty())return false;
            order.resize(triangles.size());std::iota(order.begin(),order.end(),0u);
            nodes.clear();NodeBuild(0,unsigned(order.size()));return true;
        }
        Hit Trace(Point origin,Point direction,double limit=4)const
        {Hit h;h.t=limit;if(!nodes.empty())TraceNode(0,origin,direction,h);return h;}
    private:
        struct Node {Point lo,hi;unsigned first=0,last=0,left=0,right=0;};
        std::vector<Node> nodes;std::vector<unsigned> order;
        unsigned NodeBuild(unsigned first,unsigned last)
        {
            Node n;n.first=first;n.last=last;n.lo={1e20f,1e20f,1e20f};n.hi={-1e20f,-1e20f,-1e20f};
            for(unsigned i=first;i<last;++i)for(const auto p:{triangles[order[i]].a,triangles[order[i]].b,triangles[order[i]].c})
                for(unsigned a=0;a<3;++a){n.lo[a]=std::min(n.lo[a],p[a]);n.hi[a]=std::max(n.hi[a],p[a]);}
            const unsigned id=unsigned(nodes.size());nodes.push_back(n);
            if(last-first>8)
            {
                unsigned axis=0;for(unsigned a=1;a<3;++a)if(n.hi[a]-n.lo[a]>n.hi[axis]-n.lo[axis])axis=a;
                const unsigned mid=(first+last)/2;
                std::nth_element(order.begin()+first,order.begin()+mid,order.begin()+last,[&](unsigned a,unsigned b)
                {return triangles[a].a[axis]+triangles[a].b[axis]+triangles[a].c[axis]<
                    triangles[b].a[axis]+triangles[b].b[axis]+triangles[b].c[axis];});
                nodes[id].left=NodeBuild(first,mid);nodes[id].right=NodeBuild(mid,last);
            }
            return id;
        }
        void TraceNode(unsigned id,Point o,Point d,Hit& hit)const
        {
            const auto& n=nodes[id];double low=0,high=hit.t;
            for(unsigned a=0;a<3;++a)
            {
                if(std::abs(d[a])<1e-14){if(o[a]<n.lo[a]-1e-7||o[a]>n.hi[a]+1e-7)return;continue;}
                double t0=(double(n.lo[a])-o[a])/d[a],t1=(double(n.hi[a])-o[a])/d[a];
                if(t0>t1)std::swap(t0,t1);low=std::max(low,t0);high=std::min(high,t1);if(low>high+1e-8)return;
            }
            if(n.left){TraceNode(n.left,o,d,hit);TraceNode(n.right,o,d,hit);return;}
            using D=std::array<double,3>;
            const auto sub=[](Point a,Point b){return D{double(a[0])-b[0],double(a[1])-b[1],double(a[2])-b[2]};};
            const auto cross=[](D a,D b){return D{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};};
            const auto dot=[](D a,D b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];};
            const D ray={d[0],d[1],d[2]};
            for(unsigned i=n.first;i<n.last;++i)
            {
                const unsigned index=order[i];const auto& t=triangles[index];
                const auto e1=sub(t.b,t.a),e2=sub(t.c,t.a),p=cross(ray,e2);
                const double det=dot(e1,p);if(std::abs(det)<1e-14)continue;
                const auto s=sub(o,t.a);const double u=dot(s,p)/det;if(u< -1e-8||u>1+1e-8)continue;
                const auto q=cross(s,e1);const double v=dot(ray,q)/det;if(v< -1e-8||u+v>1+1e-8)continue;
                const double distance=dot(e2,q)/det;if(distance<0||distance>hit.t)continue;
                hit.valid=true;hit.t=distance;hit.u=u;hit.v=v;hit.triangle=index;hit.normal=t.normal;
                for(unsigned a=0;a<3;++a)hit.position[a]=float(o[a]+double(d[a])*distance);
            }
        }
    };
    inline Hit Ray(const Mesh& mesh,unsigned view,unsigned layout,float u,float v)
    {
        const auto out=CornerViews::Direction(view,layout),right=CornerViews::Right(view,layout),up=CornerViews::Up(view,layout);
        Point o,d;for(unsigned a=0;a<3;++a){o[a]=out[a]*2+right[a]*u-up[a]*v;d[a]=-out[a];}
        return mesh.Trace(o,d);
    }
    struct Result
    {
        CaptureOwnership::Result ownership;
        size_t cells=0,claimed=0,retained=0,removed=0,correctedDepth=0,fallback=0;
    };
    inline Result Build(const Mesh& mesh,unsigned n,unsigned layout,const uint8_t* color,uint8_t* depth,float cutoff)
    {
        Result result;
        const unsigned count=CornerViews::Count(layout),pitch=n+4,width=CornerViews::Columns(layout)*pitch;
        const auto index=[&](unsigned view,unsigned x,unsigned y)
        {return (size_t(view/CornerViews::Columns(layout))*pitch+2+y)*width+view%CornerViews::Columns(layout)*pitch+2+x;};
        result.ownership.pixels.resize(size_t(width)*2*pitch*4);
        auto& records=result.ownership.pixels;
        struct Grid {unsigned resolution=1;std::vector<uint8_t> owners;};
        std::vector<Grid> grids(mesh.triangles.size());
        for(size_t id=0;id<grids.size();++id)
        {
            const auto& t=mesh.triangles[id];float edge=0;
            for(const auto v:{Sub(t.a,t.b),Sub(t.b,t.c),Sub(t.c,t.a)})edge=std::max(edge,std::sqrt(Shell::Dot(v,v)));
            auto& g=grids[id];g.resolution=std::clamp(unsigned(std::ceil(edge*n*.5f)),1u,128u);
            g.owners.assign(size_t(g.resolution)*g.resolution*2,255);result.cells+=size_t(g.resolution)*g.resolution;
        }
        const auto cell=[&](const Hit& h)
        {
            const auto& g=grids[h.triangle];const double u=std::clamp(h.u,0.0,1.0-1e-9)*g.resolution;
            const double v=std::clamp(h.v,0.0,1.0-1e-9)*g.resolution;
            unsigned x=unsigned(u),y=unsigned(v);
            if(x+y>=g.resolution)y=g.resolution-1-x;
            const unsigned upper=(u-x+v-y>1 && x+y+1<g.resolution)?1u:0u;
            return (size_t(y)*g.resolution+x)*2+upper;
        };
        std::vector<uint8_t> retained(size_t(count)*n*n);
        const auto projected=[&](unsigned view,Point p,unsigned& x,unsigned& y)
        {
            const float u=Shell::Dot(p,CornerViews::Right(view,layout)),v=-Shell::Dot(p,CornerViews::Up(view,layout));
            if(u< -1||u>=1||v< -1||v>=1)return false;
            x=unsigned((u*.5f+.5f)*n);y=unsigned((v*.5f+.5f)*n);return x<n&&y<n;
        };
        const auto visible=[&](unsigned view,Point p)
        {
            const float u=Shell::Dot(p,CornerViews::Right(view,layout)),v=-Shell::Dot(p,CornerViews::Up(view,layout));
            if(std::abs(u)>=1||std::abs(v)>=1)return false;
            const auto hit=Ray(mesh,view,layout,u,v);if(!hit.valid)return false;
            const auto delta=Sub(hit.position,p);return Shell::Dot(delta,delta)<4e-10f;
        };
        const CaptureOwnership::Atlas reconstructed(n,layout,color,depth,cutoff);
        const auto represented=[&](unsigned view,Point p,Point normal)
        {
            // Visibility proves that this is the same original surface. Also
            // require that the retained runtime patch actually represents it;
            // a visible source triangle alone must not erase a reconstruction gap.
            const float u=Shell::Dot(p,CornerViews::Right(view,layout)),v=-Shell::Dot(p,CornerViews::Up(view,layout));
            const float fx=(u*.5f+.5f)*n,fy=(v*.5f+.5f)*n;
            const unsigned x=unsigned(fx),y=unsigned(fy);if(x>=n||y>=n)return false;
            const size_t a=index(view,x,y),b=a+1,c=a+width,d=c+1;
            if(x+1<n && y+1<n && records[4*a+3]>.5f && records[4*b+3]>.5f &&
                records[4*c+3]>.5f && records[4*d+3]>.5f)
            {
                const float height=CaptureOwnership::SurfacePatchConnectedHeight(records[4*a+2],records[4*b+2],
                    records[4*c+2],records[4*d+2],fx-x,fy-y);
                return std::abs(height-Shell::Dot(p,CornerViews::Direction(view,layout)))<=.5f/n;
            }
            const auto patch=reconstructed.Read(view,u,v,false);if(!patch.valid)return false;
            const auto delta=Sub(p,patch.position);
            return Shell::Dot(delta,delta)<=.25f/(n*n) && std::abs(Shell::Dot(normal,patch.normal))>.75f;
        };
        for(unsigned view=0;view<count;++view)
        {
            const auto out=CornerViews::Direction(view,layout);
            std::vector<Hit> hits(size_t(n)*n);std::vector<uint8_t> force(size_t(n)*n);
            for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x)
            {
                const size_t at=index(view,x,y);if(color[4*at+3]/255.f<cutoff)continue;
                auto h=Ray(mesh,view,layout,(x+.5f)*2/n-1,(y+.5f)*2/n-1);
                float captured;std::memcpy(&captured,depth+16*at+12,4);
                if(h.valid && std::abs((1-2*captured)-Shell::Dot(h.position,out))<=1.f/n)
                {
                    hits[size_t(y)*n+x]=h;
                    const float precise=float((h.t-1)*.5);std::memcpy(depth+16*at+12,&precise,4);++result.correctedDepth;
                }
            }
            // Persistent coverage lives in triangle/barycentric space, not in
            // a reconstructed depth sheet or screen-space projection mask.
            for(size_t id=0;id<mesh.triangles.size();++id)
            {
                const auto& t=mesh.triangles[id];if(std::abs(Shell::Dot(t.normal,out))<.15f)continue;
                auto& g=grids[id];const unsigned r=g.resolution;
                const auto position=[&](float u,float v)
                {Point p;for(unsigned a=0;a<3;++a)p[a]=t.a[a]+u*(t.b[a]-t.a[a])+v*(t.c[a]-t.a[a]);return p;};
                for(unsigned y=0;y<r;++y)for(unsigned x=0;x+y<r;++x)for(unsigned upper=0;upper<2;++upper)
                {
                    if(upper && x+y+1>=r)continue;
                    const size_t slot=(size_t(y)*r+x)*2+upper;if(g.owners[slot]!=255)continue;
                    const Point a=position(float(x+upper)/r,float(y+upper)/r);
                    const Point b=position(float(x+1)/r,float(y)/r),c=position(float(x)/r,float(y+1)/r);
                    Point p;for(unsigned axis=0;axis<3;++axis)p[axis]=(a[axis]+b[axis]+c[axis])/3;
                    unsigned px,py;if(!projected(view,p,px,py))continue;
                    const auto& stored=hits[size_t(py)*n+px];if(!stored.valid)continue;
                    if(stored.triangle!=id && (std::abs(Shell::Dot(stored.normal,t.normal))<.95f ||
                        std::abs(Shell::Dot(Sub(p,stored.position),t.normal))>1e-4f))continue;
                    if(!visible(view,p)||!visible(view,a)||!visible(view,b)||!visible(view,c))continue;
                    g.owners[slot]=uint8_t(view);force[size_t(py)*n+px]=1;++result.claimed;
                }
            }
            for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x)
            {
                const size_t at=index(view,x,y),pixel=size_t(y)*n+x;
                if(color[4*at+3]/255.f<cutoff)continue;
                const auto& center=hits[pixel];
                bool keep=force[pixel] || !center.valid || (layout==3 && view<2);
                unsigned owner=view;
                for(unsigned tap=0;tap<5 && !keep;++tap)
                {
                    const float dx=tap==1?-.25f:tap==2?.25f:0,dy=tap==3?-.25f:tap==4?.25f:0;
                    const auto h=tap==0?center:Ray(mesh,view,layout,(x+.5f+dx)*2/n-1,(y+.5f+dy)*2/n-1);
                    if(!h.valid){keep=true;break;}
                    const unsigned previous=grids[h.triangle].owners[cell(h)];
                    unsigned px,py;
                    if(previous>=view || !projected(previous,h.position,px,py) ||
                        !retained[size_t(previous)*n*n+size_t(py)*n+px] || !visible(previous,h.position) ||
                        !represented(previous,h.position,h.normal))
                        keep=true;
                    else owner=std::min(owner,previous);
                }
                records[4*at]=float((keep?view:owner)+1);records[4*at+1]=3; // source-surface schema
                ++result.ownership.covered[view];
                if(keep){retained[size_t(view)*n*n+pixel]=1;++result.retained;++result.ownership.claimed[view];}
                else {++result.removed;++result.ownership.assigned;}
                if(!center.valid)++result.fallback;
            }
            // Shared corners come directly from original-mesh rays. Never
            // interpolate a corner across incompatible neighboring surfaces.
            for(unsigned y=1;y<n;++y)for(unsigned x=1;x<n;++x)
            {
                const auto corner=Ray(mesh,view,layout,x*2.f/n-1,y*2.f/n-1);if(!corner.valid)continue;
                bool supported=true;
                for(int dy=-1;dy<=0;++dy)for(int dx=-1;dx<=0;++dx)
                {
                    const auto& h=hits[size_t(int(y)+dy)*n+int(x)+dx];
                    if(!h.valid || std::abs(Shell::Dot(h.normal,corner.normal))<.8f ||
                        std::abs(Shell::Dot(Sub(corner.position,h.position),h.normal))>2.f/n)supported=false;
                }
                if(supported)
                {
                    const size_t at=index(view,x,y);records[4*at+2]=Shell::Dot(corner.position,out);records[4*at+3]=1;
                    ++result.ownership.connectedVertices;
                }
            }
        }
        return result;
    }
}
