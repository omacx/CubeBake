#pragma once
#include "ConnectedSurfaceAtlas.h"

namespace BoxImpostor::FoliageSurfaceAtlas
{
    using namespace ConnectedSurfaceAtlas;
    // Coverage is a 3x3 bit mask stored in the existing face record. All
    // integers through 2047 (including lighting flags) are exactly representable in FP16.
    struct Sample {float height=0;Point normal{},shade{};bool valid=false;bool duplicate=false;bool leaf=false;float roughness=.5f,specularAo=1;};
    // Remaining vertex record lane is an exact 10-bit integer in FP16.
    inline float PackLighting(float roughness,float specularAo)
    {return float(unsigned(std::round(std::clamp(roughness,0.f,1.f)*31))+
        32*unsigned(std::round(std::clamp(specularAo,0.f,1.f)*31)));}
    inline Point DecodeNormal(uint8_t x,uint8_t y,Point fallback)
    {
        Point p{2*x/255.f-1,2*y/255.f-1,0};
        p[2]=1-std::abs(p[0])-std::abs(p[1]);
        if(p[2]<0)
        {
            const float a=p[0],b=p[1];
            p[0]=(1-std::abs(b))*(a<0?-1:1);p[1]=(1-std::abs(a))*(b<0?-1:1);
        }
        p=Shell::Unit(p);
        return Shell::Dot(p,fallback)<0?Mul(p,-1):p;
    }
    inline unsigned LightingCoverage(unsigned coverage,bool leaf,bool properties)
    {return coverage|(properties?(1024u|(leaf?512u:0u)):0u);}
    inline Surface Build(unsigned n,unsigned layout,const uint8_t* color,const uint8_t* depth,float cutoff,
        const std::atomic<bool>* cancel=nullptr,unsigned budget=8000,bool preserveCoverage=false,const uint8_t* properties=nullptr)
    {
        if(n<3||!budget)return Failed("Invalid foliage surface budget");
        const unsigned pitch=n+4,width=7*pitch;
        std::vector<Sample> samples(size_t(14)*n*n);
        const auto sample=[&](unsigned v,unsigned x,unsigned y)->Sample&{return samples[(size_t(v)*n+y)*n+x];};
        const auto position=[&](unsigned v,float x,float y,float h)
        {return CornerViews::Position(v,2*x/n-1,1-2*y/n,(1-h)*.5f,layout);};
        for(unsigned v=0;v<14;++v)
        {
            if(!CornerViews::ActiveSlot(v,layout))continue;
            const auto out=CornerViews::Direction(v,layout);
            for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x)
            {
                const size_t at=(size_t(v/7)*pitch+y+2)*width+v%7*pitch+x+2;
                if(color[4*at+3]/255.f<cutoff)continue;
                float data[4];std::memcpy(data,depth+16*at,16);
                if(!std::isfinite(data[3])||data[3]<0||data[3]>1)continue;
                auto& s=sample(v,x,y);s.height=1-2*data[3];s.valid=true;
                Point normal{2*data[0]-1,2*data[1]-1,2*data[2]-1};
                if(!std::isfinite(Shell::Dot(normal,normal))||Shell::Dot(normal,normal)<.1f)normal=out;
                s.normal=Shell::Unit(normal);
                if(Shell::Dot(s.normal,out)<0)s.normal=Mul(s.normal,-1);
                s.shade=s.normal;
                if(properties)
                {
                    const auto* materialData=properties+at*4;
                    s.leaf=(materialData[0]&128)!=0;s.specularAo=(materialData[0]&127)/127.f;
                    s.roughness=materialData[1]/255.f;s.shade=DecodeNormal(materialData[2],materialData[3],s.normal);
                }
            }
        }
        // Reject a duplicate only if a better-facing view sees the same
        // position in a fully covered neighborhood. Thin edges are retained.
        for(unsigned v=0;v<14;++v)
        {
            if(cancel&&cancel->load())return Failed("Cancelled");
            const auto out=CornerViews::Direction(v,layout);
            for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x)
            {
                auto& s=sample(v,x,y);if(!s.valid)continue;
                const Point p=position(v,x+.5f,y+.5f,s.height);
                const float own=std::abs(Shell::Dot(s.normal,out));
                for(unsigned other=0;other<v;++other)
                {
                    
                    const auto otherOut=CornerViews::Direction(other,layout);
                    const float score=std::abs(Shell::Dot(s.normal,otherOut));
                    if(score<own-.05f)continue;
                    const float fx=(Shell::Dot(p,CornerViews::Right(other,layout))*.5f+.5f)*n-.5f;
                    const float fy=(-Shell::Dot(p,CornerViews::Up(other,layout))*.5f+.5f)*n-.5f;
                    const int ix=int(std::floor(fx)),iy=int(std::floor(fy));
                    if(ix<0||iy<0||ix+1>=int(n)||iy+1>=int(n))continue;
                    const auto a=sample(other,ix,iy),b=sample(other,ix+1,iy),c=sample(other,ix,iy+1),d=sample(other,ix+1,iy+1);
                    if(!a.valid||!b.valid||!c.valid||!d.valid||a.duplicate||b.duplicate||c.duplicate||d.duplicate)continue;
                    const float lo=std::min({a.height,b.height,c.height,d.height}),hi=std::max({a.height,b.height,c.height,d.height});
                    if(hi-lo>3.f/n)continue;
                    const float u=fx-ix,w=fy-iy;
                    const float h=(a.height*(1-u)+b.height*u)*(1-w)+(c.height*(1-u)+d.height*u)*w;
                    if(std::abs(h-Shell::Dot(p,otherOut))<.35f/n&&std::abs(Shell::Dot(s.normal,a.normal))>.8f)
                    {s.duplicate=true;break;}
                }
            }
        }
        // Start at native coverage (3x3 texels). If the fixed section budget
        // is exceeded, group a larger footprint but retain separated depth
        // layers. No dense volume or additional texture is exported.
        for(unsigned block=3*std::max(1u,(n+127)/128);block<=n+3;block+=3)
        {
            Surface s;s.foliage=true;s.resolution=block;
            bool overflow=false;
            std::vector<float> priorities;
            for(unsigned v=0;v<14&&!overflow;++v)
            {
                if(cancel&&cancel->load())return Failed("Cancelled");
                const auto out=CornerViews::Direction(v,layout),right=CornerViews::Right(v,layout),up=CornerViews::Up(v,layout);
                for(unsigned by=0;by<n&&!overflow;by+=block)for(unsigned bx=0;bx<n&&!overflow;bx+=block)
                {
                    const unsigned w=std::min(block,n-bx),h=std::min(block,n-by);
                    struct Observation{unsigned x,y;float depth;Point normal;};
                    std::vector<Observation> pending;
                    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)
                    {const auto& a=sample(v,bx+x,by+y);if(a.valid&&!a.duplicate)pending.push_back({x,y,a.height,a.normal});}
                    while(!pending.empty())
                    {
                        const auto anchor=pending.back();
                        // Estimate a plane from the captured normal; constrain
                        // slope to avoid extrapolating grazing leaf cards.
                        const float facing=std::max(.25f,Shell::Dot(anchor.normal,out));
                        const auto slope=[&](bool xAxis,float estimate)
                        {
                            const int x=int(bx+anchor.x),y=int(by+anchor.y);float sum=0;unsigned count=0;
                            for(int sign:{-1,1})
                            {
                                const int u=x+(xAxis?sign:0),q=y+(xAxis?0:sign);
                                if(u<0||q<0||u>=int(n)||q>=int(n))continue;
                                const auto& neighbor=sample(v,u,q);
                                const float delta=(neighbor.height-anchor.depth)*sign;
                                if(neighbor.valid&&Shell::Dot(neighbor.normal,anchor.normal)>.7f&&std::abs(delta-estimate)<2.f/n)
                                {sum+=delta;++count;}
                            }
                            return count?sum/count:std::clamp(estimate,-1.f/n,1.f/n);
                        };
                        const float dx=slope(true,std::clamp(-Shell::Dot(anchor.normal,right)*2/n/facing,-4.f/n,4.f/n));
                        const float dy=slope(false,std::clamp(Shell::Dot(anchor.normal,up)*2/n/facing,-4.f/n,4.f/n));
                        const auto plane=[&](float x,float y){return anchor.depth+dx*(x-anchor.x-.5f)+dy*(y-anchor.y-.5f);};
                        unsigned mask=0,counts[9]{},total[9]{};
                        float supportLeft=float(w),supportTop=float(h),supportRight=0,supportBottom=0;
                        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)
                            ++total[std::min(2u,unsigned((x+.5f)*3/w))+3*std::min(2u,unsigned((y+.5f)*3/h))];
                        Point normal{},shadeSum{};
                        float roughSum=0,aoSum=0;unsigned shadeCount=0;
                        const auto& materialAnchor=sample(v,bx+anchor.x,by+anchor.y);
                        auto end=std::remove_if(pending.begin(),pending.end(),[&](const Observation& a)
                        {
                            if(std::abs(a.depth-plane(a.x+.5f,a.y+.5f))>.9f/n||Shell::Dot(a.normal,anchor.normal)<.65f)return false;
                            const unsigned cell=std::min(2u,unsigned((a.x+.5f)*3/w))+3*std::min(2u,unsigned((a.y+.5f)*3/h));
                            ++counts[cell];normal=Add(normal,a.normal);
                            if(properties)
                            {
                                const auto& source=sample(v,bx+a.x,by+a.y);
                                if(source.leaf==materialAnchor.leaf)
                                {shadeSum=Add(shadeSum,source.shade);roughSum+=source.roughness;aoSum+=source.specularAo;++shadeCount;}
                            }
                            supportLeft=std::min(supportLeft,float(a.x));supportTop=std::min(supportTop,float(a.y));
                            supportRight=std::max(supportRight,float(a.x+1));supportBottom=std::max(supportBottom,float(a.y+1));return true;
                        });
                        pending.erase(end,pending.end());
                        // Conservative coarse masks: don't fill cells mostly
                        // made of transparent pixels. At native 3x3 this is
                        // an exact alpha-tested occupancy mask.
                        if(preserveCoverage && block>3)
                        {
                            // An already-owned texel is evidence of the same leaf plane,
                            // not transparent space. Count only depth/normal-compatible
                            // neighbors; never create a patch with no unique sample.
                            for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)
                            {
                                const auto& a=sample(v,bx+x,by+y);
                                if(!a.valid||!a.duplicate||std::abs(a.height-plane(x+.5f,y+.5f))>.9f/n||
                                    Shell::Dot(a.normal,anchor.normal)<.65f)continue;
                                const unsigned cell=std::min(2u,unsigned((x+.5f)*3/w))+3*std::min(2u,unsigned((y+.5f)*3/h));
                                ++counts[cell];
                                supportLeft=std::min(supportLeft,float(x));supportTop=std::min(supportTop,float(y));
                                supportRight=std::max(supportRight,float(x+1));supportBottom=std::max(supportBottom,float(y+1));
                            }
                        }
                        for(unsigned i=0;i<9;++i)
                            if(counts[i] && (preserveCoverage ? counts[i]*2>=total[i] : counts[i]*3>=total[i]*2))mask|=1u<<i;
                        if(preserveCoverage && block>3)
                        {
                            // Accept a sparse cell only if a neighboring cell
                            // confirms continuity of the same observed plane.
                            const unsigned strong=mask;
                            for(unsigned i=0;i<9;++i)
                            {
                                if(!counts[i] || (strong&(1u<<i)))continue;
                                const unsigned neighbors=(i%3?1u<<(i-1):0)|(i%3<2?1u<<(i+1):0)|
                                    (i>=3?1u<<(i-3):0)|(i<6?1u<<(i+3):0);
                                if(strong&neighbors)mask|=1u<<i;
                            }
                        }
                        if(w<3||h<3)for(unsigned cy=0;cy<3;++cy)for(unsigned cx=0;cx<3;++cx)
                        {const unsigned ix=std::min(w-1,unsigned((cx+.5f)*w/3)),iy=std::min(h-1,unsigned((cy+.5f)*h/3));
                        const unsigned from=std::min(2u,unsigned((ix+.5f)*3/w))+3*std::min(2u,unsigned((iy+.5f)*3/h));if(mask&(1u<<from))mask|=1u<<(cx+3*cy);}
                        if(!mask)
                        {
                            if(!preserveCoverage)continue;
                            // No cell passed the coarse threshold. Keep an exact
                            // one-texel patch rather than deleting a thin leaf
                            // or expanding it into a whole coarse mask cell.
                            const unsigned id=unsigned(s.vertices.size());
                            const float ax=float(anchor.x),ay=float(anchor.y);
                            for(const auto& p:{std::array<float,2>{ax,ay},{ax+1,ay},{ax+1,ay+1},{ax,ay+1}})
                                s.vertices.push_back({position(v,bx+p[0],by+p[1],plane(p[0],p[1])),properties?materialAnchor.shade:anchor.normal,properties?PackLighting(materialAnchor.roughness,materialAnchor.specularAo):0.f});
                            s.quads.push_back({id,id+1,id+2,id+3});
                            s.appearance.push_back({bx+anchor.x,by+anchor.y,v,false,LightingCoverage(511,materialAnchor.leaf,properties!=nullptr)});
                            priorities.push_back(.25f*(.5f+.5f*facing));
                            continue;
                        }
                        // Crop full rectangular masks to their actual footprint.
                        unsigned left=3,top=3,rightCell=0,bottom=0,occupied=0;
                        for(unsigned i=0;i<9;++i)if(mask&(1u<<i))
                        {left=std::min(left,i%3);top=std::min(top,i/3);rightCell=std::max(rightCell,i%3);bottom=std::max(bottom,i/3);++occupied;}
                        float x0=0,y0=0,x1=float(w),y1=float(h);
                        if(occupied==(rightCell-left+1)*(bottom-top+1))
                        {x0=w*(left/3.f);y0=h*(top/3.f);x1=w*((rightCell+1)/3.f);y1=h*((bottom+1)/3.f);mask=511;}
                        // Score by actual supported area and normal incidence.
                        // Tiny isolated leaf samples remain eligible; unlike
                        // coarsening the mask, budgeting does not erase them all.
                        if(preserveCoverage && mask==511)
                        {
                            // Clip rectangular patches to actual sampled extent (not the coarser bit cell).
                            x0=std::max(x0,supportLeft);y0=std::max(y0,supportTop);
                            x1=std::min(x1,supportRight);y1=std::min(y1,supportBottom);
                            if(x1<=x0||y1<=y0)continue;
                        }
                        if(occupied<=2&&mask==511)
                        {
                            // Sparse footprints are conservative surfels;
                            // avoid ballooning tiny foliage at oblique views.
                            const float shrink=preserveCoverage?.9f:.8f,xc=(x0+x1)*.5f,yc=(y0+y1)*.5f;
                            x0=xc+(x0-xc)*shrink;x1=xc+(x1-xc)*shrink;
                            y0=yc+(y0-yc)*shrink;y1=yc+(y1-yc)*shrink;
                        }
                        priorities.push_back(occupied*(.5f+.5f*facing));
                        const Point geometric=Shell::Dot(normal,normal)>.1f?Shell::Unit(normal):anchor.normal;
                        const Point shade=properties&&shadeCount&&Shell::Dot(shadeSum,shadeSum)>.1f?Shell::Unit(shadeSum):geometric;
                        const float lighting=properties?PackLighting(shadeCount?roughSum/shadeCount:materialAnchor.roughness,
                            shadeCount?aoSum/shadeCount:materialAnchor.specularAo):0.f;
                        const unsigned id=unsigned(s.vertices.size());
                        for(const auto& p:{std::array<float,2>{x0,y0},{x1,y0},{x1,y1},{x0,y1}})
                            s.vertices.push_back({position(v,bx+p[0],by+p[1],plane(p[0],p[1])),shade,lighting});
                        s.quads.push_back({id,id+1,id+2,id+3});
                        s.appearance.push_back({bx+anchor.x,by+anchor.y,v,false,LightingCoverage(mask,materialAnchor.leaf,properties!=nullptr)});
                    }
                }
            }
            if(!s.quads.empty())
            {
                if(s.quads.size()>budget)
                {
                    // Preserve spatial distribution: prioritize samples
                    // within each small common-space cell, then select the
                    // strongest unique observations globally.
                    std::map<std::array<int,3>,unsigned> counts;
                    std::vector<unsigned> order(s.quads.size());std::iota(order.begin(),order.end(),0u);
                    std::stable_sort(order.begin(),order.end(),[&](unsigned a,unsigned b){return priorities[a]>priorities[b];});
                    for(unsigned i:order)
                    {
                        Point p{};for(unsigned id:s.quads[i])p=Add(p,Mul(s.vertices[id].p,.25f));
                        std::array<int,3> key{int(std::floor(p[0]*48)),int(std::floor(p[1]*48)),int(std::floor(p[2]*48))};
                        priorities[i]/=1.f+.4f*counts[key]++;
                    }
                    std::partial_sort(order.begin(),order.begin()+budget,order.end(),[&](unsigned a,unsigned b){return priorities[a]>priorities[b];});
                    Surface reduced;reduced.foliage=true;reduced.resolution=block;
                    for(unsigned q=0;q<budget;++q)
                    {
                        unsigned f=order[q],id=unsigned(reduced.vertices.size());
                        for(unsigned index:s.quads[f])reduced.vertices.push_back(s.vertices[index]);
                        reduced.quads.push_back({id,id+1,id+2,id+3});reduced.appearance.push_back(s.appearance[f]);
                    }
                    return reduced;
                }
                return s;
            }
        }
        return Failed("Foliage capture could not fit the shared surface budget");
    }
}
