#include "GameWaterSurface.h"
#include "GameWaterWork.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace JudasWater {
int SurfaceField::Index(int x,int y,int z) const {
    return x<0||y<0||z<0||x>=cells.x||y>=cells.y||z>=cells.z ? -1 : (z*cells.y+y)*cells.x+x;
}
namespace {
std::array<float,4> Weights(float t) {
    const float a=1-t;
    return {a*a*a/6,(3*t*t*t-6*t*t+4)/6,(-3*t*t*t+3*t*t+3*t+1)/6,t*t*t/6};
}
std::array<float,4> Derivatives(float t) {
    return {-.5f*(1-t)*(1-t),1.5f*t*t-2*t,-1.5f*t*t+t+.5f,.5f*t*t};
}
// The reference layer belongs to a whole patch. Only the cubic weights
// change as we move between its corners.
int SelectLayer(const SurfaceField& field,int x,int z,float height,float lower) {
    x=std::clamp(x,0,field.cells.x-1);
    z=std::clamp(z,0,field.cells.z-1);
    int selected=-1;
    float distance=lower<0?field.spacing*1.6f:std::numeric_limits<float>::max();
    for(int y=0;y<field.cells.y;) {
        const int j=field.Index(x,y,z);
        const auto v=field.intervals[j];
        if(v.z<=0){y=std::max(y+1,int(v.w));continue;}
        if(lower<=-2) {
            if(v.z==-lower)return j;
        } else if(v.x>height)break;
        else if(v.y>lower&&std::abs(v.y-height)<distance){selected=j;distance=std::abs(v.y-height);}
        y=std::max(y+1,int(std::ceil(v.y/field.spacing-.0001f)));
    }
    return selected;
}
template<class Layer>
SurfaceField::Sample Interpolate(const SurfaceField& field,float x,float z,float height,Layer layer) {
    const float spacing=field.spacing;
    SurfaceField::Sample out; out.height=height;
    const float px=x/spacing-.5f,pz=z/spacing-.5f;
    const int ix=int(std::floor(px)),iz=int(std::floor(pz));
    const auto wx=Weights(px-ix),wz=Weights(pz-iz),dx=Derivatives(px-ix),dz=Derivatives(pz-iz);
    float sum=0,bottom=0,total=0;glm::vec2 derivative(0),weightDerivative(0),velocity(0);
    for(int b=0;b<4;++b) for(int a=0;a<4;++a) {
        const int selected=layer(ix+a-1,iz+b-1);
        if(selected<0)continue;
        const float w=wx[a]*wz[b],h=field.intervals[selected].y;
        const glm::vec2 d(dx[a]*wz[b],wx[a]*dz[b]);
        sum+=w*h;total+=w;derivative+=d*h;weightDerivative+=d;
        bottom+=w*field.intervals[selected].x;
        velocity+=field.flow[selected]*w;
    }
    out.coverage=total;
    if(total>1e-6f) {
        out.height=sum/total;
        out.bottom=bottom/total;
        out.gradient=(derivative*total-sum*weightDerivative)/(total*total*spacing);
        out.velocity=velocity/total;
    }
    return out;
}
}
SurfaceField::Sample SurfaceField::At(float x,float z,float height,float lower) const {
    return Interpolate(*this,x,z,height,[&](int xx,int zz){return SelectLayer(*this,xx,zz,height,lower);});
}
// One pair of optical samples per column in the ordinary case. When a cave
// has several layers, index by the run's first voxel. A stacked pool must
// never inherit the velocity or wash of a different pool above it.
void SurfaceField::PrepareMotion(const SurfaceField* before,float dt) {
    motion.clear();
    crests.clear();
    if(intervals.empty())return;
    if(before && (before->cells!=cells || before->spacing!=spacing ||
       before->origin!=origin || before->rotation!=rotation || dt<=0 ||
       dt>.067f || before->intervals.size()!=intervals.size()))before=nullptr;
    const int count=cells.x*cells.z;
    bool stacked=false;
    for(int z=0;z<cells.z&&!stacked;++z)for(int x=0;x<cells.x;++x){
        bool wet=false;
        for(int y=0;y<cells.y;){
            const auto& v=intervals[Index(x,y,z)];
            if(v.z<=0){y=std::max(y+1,int(v.w));continue;}
            if(wet){stacked=true;break;}
            wet=true;
            y=std::max(y+1,int(std::ceil(v.y/spacing-.0001f)));
        }
        if(stacked)break;
    }
    motion.resize(2*(stacked?intervals.size():std::size_t(count)),glm::vec4(0));
    if(!stacked)crests.resize((count+1)/2,glm::vec4(0));
    const float build=1-std::exp(-dt/.025f),decay=1-std::exp(-dt/.085f);
    const float rise=1-std::exp(-dt/.04f),fall=1-std::exp(-dt/.12f),drift=1-std::exp(-dt/.07f);
    for(int z=0;z<cells.z;++z)for(int x=0;x<cells.x;++x)for(int y=0;y<cells.y;){
        const int i=Index(x,y,z),col=z*cells.x+x;
        const auto v=intervals[i];
        if(v.z<=0){y=std::max(y+1,int(v.w));continue;}
        const int pair=2*(stacked?i:col);
        glm::vec2 u=flow[i];
        // Limit the travel of fine detail only, leaving the physical velocity
        // and the current interval's height and thickness intact.
        const float speed=glm::length(u);
        if(speed>1.5f)u*=1.5f/speed;
        glm::vec4 target(v.y,std::min(2.f,v.w),u);
        // A single-cell peak gives the cubic surface a sharp, grid-locked
        // curvature extremum. Filter only the optical reconstruction input.
        // Opposite pairs preserve a plane and never sample through a dry gap.
        float cap=0;
        if(!stacked && v.z>=2 && v.y-v.x>spacing*.1f){
            auto bend=[&](int stride){
                const auto a=intervals[i-stride],b=intervals[i+stride];
                if(a.z!=v.z || b.z!=v.z)return 0.f;
                return (a.y-v.y)+(b.y-v.y);
            };
            float correction=0;
            if(x && x+1<cells.x)correction+=bend(1);
            if(z && z+1<cells.z)correction+=bend(cells.x*cells.y);
            const float limit=std::min(.1f*spacing,.25f*(v.y-v.x));
            cap=glm::smoothstep(.14f,1.35f,-correction/(spacing*spacing));
            target.x+=std::clamp(.125f*correction,-limit,limit);
        }
        float oldCap=before?0.f:cap;
        glm::vec4 start=target;
        if(before) {
            const auto old=before->intervals[i];
            // A newly wetted run starts from its current surface, never an
            // invented height across air. A dry run has no history at all.
            start={target.x,0,0,0};
            if(old.z>0 && old.x==v.x && std::abs(old.y-v.y)<=spacing) {
                const int j=2*(before->motion.size()==2u*count?col:i);
                if(!stacked && !before->crests.empty())
                    oldCap=before->crests[col/2][2*(col%2)+1];
                if(!before->motion.empty())start=before->motion[j+1];
                else start={old.y,std::min(2.f,old.w),before->flow[i]};
            }
            // Height follows the reconstructed sample without temporal lag.
            target=glm::mix(start,target,glm::vec4(1,target.y>start.y?rise:fall,drift,drift));
        }
        if(!stacked){
            auto& history=crests[col/2];
            history[2*(col%2)]=oldCap;
            history[2*(col%2)+1]=glm::mix(oldCap,cap,cap>oldCap?build:decay);
        }
        motion[pair]=start;
        motion[pair+1]=target;
        y=std::max(y+1,int(std::ceil(v.y/spacing-.0001f)));
    }
}
bool SurfaceField::SameTopology(const SurfaceField& other) const {
    if(cells!=other.cells||spacing!=other.spacing||origin!=other.origin||rotation!=other.rotation||
       intervals.size()!=other.intervals.size()||sparse!=other.sparse)return false;
    std::vector<glm::vec3> a,b;
    auto runs=[](const SurfaceField& f,int x,int z,std::vector<glm::vec3>& result){
        result.clear();
        for(int y=0;y<f.cells.y;++y){const auto v=f.intervals[f.Index(x,y,z)];
            if(v.z>0&&(result.empty()||glm::vec2(result.back())!=glm::vec2(v)))result.emplace_back(v.x,v.y,v.z);}
    };
    for(int z=0;z<cells.z;++z)for(int x=0;x<cells.x;++x){
        if(sparse && ContainsColumn(x,z)!=other.ContainsColumn(x,z))return false;
        runs(*this,x,z,a);runs(other,x,z,b);if(a.size()!=b.size())return false;
        for(unsigned i=0;i<a.size();++i)
            if(a[i].z!=b[i].z||std::abs(a[i].x-b[i].x)>spacing*.1f||std::abs(a[i].y-b[i].y)>spacing*.7f)return false;
    }
    return true;
}
// Shallow water on a sloping bed can occupy successive vertical cells
// without overlapping in Y. A patch-local height test then tears a single
// surface into different sheets. Give each unambiguous sheet one identity
// for both CPU clipping and GPU displacement. Never step across an empty
// column or a complete dry cell between runs.
void SurfaceField::IdentifySheets() {
    std::vector<int> front;
    std::vector<int> visited(std::size_t(cells.x)*cells.z,0);
    const int row=cells.x, slice=cells.x*cells.y;
    int sheet=1;
    for(int start=0;start<int(intervals.size());++start) {
        if(intervals[start].z!=1) continue;
        ++sheet;
        front.clear();
        bool folds=false;
        auto add=[&](int i) {
            if(intervals[i].z!=1)return;
            intervals[i].z=float(sheet);
            front.push_back(i);
        };
        add(start);
        for(std::size_t k=0;k<front.size();++k) {
            const int i=front[k], x=i%row, y=i/row%cells.y,z=i/slice;
            if(y>0)add(i-row);
            if(y+1<cells.y)add(i+row);
            if(y==0 || intervals[i-row].z<=0) {
                auto& id=visited[z*row+x];
                if(id==sheet)folds=true;
                id=sheet;
            }
            auto side=[&](int j) {
                if(intervals[j].z>0) {add(j);return;}
                if(y>0)add(j-row);
                if(y+1<cells.y)add(j+row);
            };
            if(x>0)side(i-1);
            if(x+1<cells.x)side(i+1);
            if(z>0)side(i-slice);
            if(z+1<cells.z)side(i+slice);
        }
        // A cave connected elsewhere can fold over itself. Preserve the
        // existing height-based selection locally instead of sealing its air.
        if(folds)for(const int i:front)intervals[i].z=0.5f;
    }
}
SurfaceField BuildSurfaceField(const Grid &grid,bool identifySheets) {
    SurfaceField field;
    const auto &c=grid.Configuration();field.cells=c.cells;field.spacing=c.cellSize;
    field.origin=grid.ToWorld({0,0,0});field.rotation=c.rotation;
    const auto &cells=grid.Cells();const auto n=c.cells;const float h=c.cellSize;
    field.intervals.resize(cells.size(),glm::vec4(-1,-1,0,0));field.flow.resize(cells.size());
    if(cells.empty())return field;
    std::vector<float> levels(cells.size(),-1);
    // Sub-2 mm films remain physical water but do not spawn shimmering sheets.
    const double epsilon=std::max(double(h*h*.002f),double(h*h*h)*c.minimumMobileFraction);
    for(int i=0;i<int(cells.size());++i)
        if(cells[i].water>epsilon)grid.CellSurface(i,levels[i]);
    const auto physical=levels;
    // A swimmer or floating solid excludes physical volume. Its visible hull
    // occludes the water; that exclusion must not punch a voxel-shaped air hole
    // in the optical medium around an immersed camera.
    std::vector<unsigned char> excluded(cells.size());
    std::vector<int> distance(cells.size(),-1),front;
    std::vector<float> support(cells.size());
    std::vector<unsigned> witnesses(cells.size());
    for(std::size_t i=0;i<cells.size();++i)
        excluded[i]=cells[i].staticCapacity-cells[i].capacity>=h*h*h*.02f;
    const std::array<glm::ivec2,4> neighbours={glm::ivec2(-1,0),{1,0},{0,-1},{0,1}};
    for(int z=0;z<n.z;++z)for(int y=0;y<n.y;++y)for(int x=0;x<n.x;++x) {
        const int i=grid.Index(x,y,z);
        if(!excluded[i])continue;
        float sum=0;int count=0;
        for(const auto offset:neighbours) {
            const int j=grid.Index(x+offset.x,y,z+offset.y);
            if(j>=0&&!excluded[j]&&physical[j]>y*h&&grid.StaticOpening(i,j)>0){sum+=physical[j];++count;}
        }
        if(count){levels[i]=std::max(levels[i],sum/count);distance[i]=0;front.push_back(i);}
    }
    // Continue through the whole connected exclusion, not merely its outer
    // cell ring. Multi-source breadth-first fronts average equal-distance wet
    // witnesses deterministically. Never fill ordinary dry cells, rise into a
    // dry layer, or cross a closed static aperture. This remains optical data.
    for(std::size_t at=0;at<front.size();++at){
        const int i=front[at],x=i%n.x,y=(i/n.x)%n.y,z=i/(n.x*n.y);
        for(const auto offset:neighbours){
            const int j=grid.Index(x+offset.x,y,z+offset.y);
            if(j<0||!excluded[j]||grid.StaticOpening(i,j)<=0)continue;
            if(distance[j]<0){distance[j]=distance[i]+1;front.push_back(j);}
            if(distance[j]==distance[i]+1){
                support[j]+=levels[i];++witnesses[j];
                levels[j]=std::max(physical[j],support[j]/witnesses[j]);
            }
        }
    }
    // A solid can also be a dam. Don't extrapolate a sheet through its
    // downstream face into open air. Retain physical water, direct wet
    // witnesses and the enclosed interior around immersed cameras.
    for(const int i:front) {
        if(distance[i]<=0 || physical[i]>=0)continue;
        const int x=i%n.x,y=(i/n.x)%n.y,z=i/(n.x*n.y);
        for(const auto offset:neighbours) {
            const int j=grid.Index(x+offset.x,y,z+offset.y);
            if(j>=0 && !excluded[j] && physical[j]<0 && grid.StaticOpening(i,j)>0) {
                levels[i]=-1;
                break;
            }
        }
    }
    for(int z=0;z<n.z;++z)for(int x=0;x<n.x;++x)for(int y=0;y<n.y;) {
        if(levels[grid.Index(x,y,z)]<0){++y;continue;}
        const int first=y;float top=levels[grid.Index(x,y,z)];
        // Consecutive occupied coarse cells form one visible water column.
        // Their unresolved partial-cell voids are not separate glass sheets.
        // A genuinely dry cell still separates layers/cave air, independently
        // of moving-solid continuation and of the physical material ledger.
        while(y+1<n.y&&levels[grid.Index(x,y+1,z)]>=0)
            top=levels[grid.Index(x,++y,z)];
        // Surface reconstruction selects a wet run by its first cell.
        // Copy the top current throughout that run so a deep trough doesn't
        // report bed velocity at the crest. Dry gaps still split layers.
        const auto v=glm::conjugate(c.rotation)*grid.Velocity(
            grid.ToWorld({(x+.5f)*h,(y+.5f)*h,(z+.5f)*h}));
        for(int k=first;k<=y;++k) {
            const int i=grid.Index(x,k,z);
            field.intervals[i]={first*h,top,1,glm::length(v)};
            field.flow[i]={v.x,v.z};
        }
        ++y;
    }
    // Dry entries carry a next-wet-run link. Interpolation visits connected
    // columns rather than scanning every cell or assuming all tops occupy the
    // same Y cell. Wet entries retain physical activity in their fourth lane.
    for(int z=0;z<n.z;++z)for(int x=0;x<n.x;++x){
        int next=n.y;
        for(int y=n.y-1;y>=0;--y){auto& v=field.intervals[field.Index(x,y,z)];if(v.z>0)next=y;else v.w=float(next);}
    }
    if(identifySheets)field.IdentifySheets();
    return field;
}
template<bool indexed>
static MeshData BuildSurface(const SurfaceField &field,unsigned subdivisions, JobSystem *jobs) {
    MeshData mesh;if(field.intervals.empty())return mesh;
    const auto n=field.cells;const float h=field.spacing;
    subdivisions=std::clamp(subdivisions,1u,6u);
    // One patch per visible column run, independent of its top's Y cell.
    // Height differences within connected water must not spawn overlapping
    // patches and false curtains extending to the pool floor.
    struct Patch {int x,z;float bottom,top,sheet;};
    std::vector<Patch> sources;
    std::vector<std::vector<Patch>> columns(std::size_t(n.x)*n.z);
    for(int z=0;z<n.z;++z)for(int x=0;x<n.x;++x)for(int y=0;y<n.y;){
        const auto v=field.intervals[field.Index(x,y,z)];
        if(v.z<=0){y=std::max(y+1,int(v.w));continue;}
        Patch patch{x,z,v.x,v.y,v.z};sources.push_back(patch);columns[z*n.x+x].push_back(patch);
        y=std::max(y+1,int(std::ceil(v.y/h-.0001f)));
    }
    for(const auto& patch:sources)for(int dz=-1;dz<=1;++dz)for(int dx=-1;dx<=1;++dx){
        const int x=patch.x+dx,z=patch.z+dz;if(!field.ContainsColumn(x,z))continue;
        auto& column=columns[z*n.x+x];
        const bool overlap=std::any_of(column.begin(),column.end(),[&](const auto& v){return patch.sheet>=2?v.sheet==patch.sheet:v.bottom<patch.top&&v.top>patch.bottom;});
        if(!overlap)column.push_back({x,z,patch.bottom,patch.top,patch.sheet});
    }
    struct Point {MeshVertex vertex;float coverage;};
    auto point=[&](float x,float z,float height,float lower,const auto& layer) {
        const auto s=Interpolate(field,x,z,height,layer);MeshVertex v;
        v.position=field.origin+field.rotation*glm::vec3(x,s.height,z);
        v.normal=field.rotation*glm::normalize(glm::vec3(-s.gradient.x,1,-s.gradient.y));
        v.uv={x,z};v.uv1=s.velocity;
        // Private water-vertex payload: stable layer reference for GPU height
        // reconstruction. No surface mass or collision data is stored here.
        v.tangent.w=height;v.tangent.y=lower;
        return Point{v,s.coverage};
    };
    // A complete pool also emits its perimeter. Reserving just the top
    // reallocated and copied the joined mesh on every wave rebuild.
    std::size_t sides=0;
    for(const auto& p:sources)
        sides+=!field.ContainsColumn(p.x-1,p.z)+!field.ContainsColumn(p.x+1,p.z)
              +!field.ContainsColumn(p.x,p.z-1)+!field.ContainsColumn(p.x,p.z+1);
    const unsigned stride=subdivisions+1;
    const auto expanded=(sources.size()*subdivisions+sides)*subdivisions*6;
    // A full rectangle has at most one border patch per exposed side.
    // Sparse fields can grow the estimate for clipped and extra dry patches.
    const auto regular=indexed && sources.size()>sides ? sources.size()-sides : 0;
    mesh.vertices.reserve(expanded-regular*(6*subdivisions*subdivisions-stride*stride));
    struct PatchData {
        std::array<int,25> layers;
        std::array<Point,49> samples;
    };
    auto prepare = [&](const Patch &patch, PatchData &data) {
        auto &layers=data.layers;
        auto &samples=data.samples;
        const int x=patch.x,z=patch.z;
        const float reference=patch.top,lower=patch.sheet>=2?-patch.sheet:patch.bottom;
        // The union of all 4x4 stencils over [x,x+1] spans five columns
        // in either direction. Reuse the same layer picks for every sample.
        for(int dz=-2;dz<=2;++dz)for(int dx=-2;dx<=2;++dx)
            layers[(dz+2)*5+dx+2]=SelectLayer(field,x+dx,z+dz,reference,lower);
        const auto layer=[&](int xx,int zz) {return layers[(zz-z+2)*5+(xx-x+2)];};
        for(unsigned b=0;b<=subdivisions;++b)for(unsigned a=0;a<=subdivisions;++a)
            samples[b*stride+a]=point((x+float(a)/subdivisions)*h,(z+float(b)/subdivisions)*h,reference,lower,layer);
    };
    auto emit = [&](const Patch &patch, const PatchData &data) {
        const auto &layers=data.layers;
        const auto &samples=data.samples;
        const int x=patch.x,z=patch.z;
        const float reference=patch.top,lower=patch.sheet>=2?-patch.sheet:patch.bottom;
        const auto layer=[&](int xx,int zz) {return layers[(zz-z+2)*5+(xx-x+2)];};
        // Complete interior stencils have unit coverage at every point.
        // They need neither clipping nor any closing faces.
        const bool interior=x>0 && x+1<n.x && z>0 && z+1<n.z &&
            std::all_of(layers.begin(),layers.end(),[](int i){return i>=0;});
        const auto first=std::uint32_t(mesh.vertices.size());
        if constexpr(indexed) {
            if(interior) {
                // Start the stream lazily so a mesh made entirely of clipped
                // patches still draws as arrays. Never weld across patches:
                // coincident points may carry different layer references.
                if(mesh.indices.empty()) {
                    mesh.indices.reserve(expanded);
                    for(std::uint32_t i=0;i<first;++i)mesh.indices.push_back(i);
                }
                for(unsigned i=0;i<stride*stride;++i)mesh.vertices.push_back(samples[i].vertex);
            }
        }
        for(unsigned b=0;b<subdivisions;++b)for(unsigned a=0;a<subdivisions;++a) {
            if(interior) {
                const auto i=b*stride+a;
                for(auto j:{i,i+stride,i+stride+1,i,i+stride+1,i+1}) {
                    if constexpr(indexed)mesh.indices.push_back(first+j);
                    else mesh.vertices.push_back(samples[j].vertex);
                }
                continue;
            }
            const std::array<Point,4> polygon={samples[b*stride+a],samples[(b+1)*stride+a],samples[(b+1)*stride+a+1],samples[b*stride+a+1]};
            std::array<Point,8> clipped;unsigned count=0;
            for(unsigned i=0;i<polygon.size();++i) {
                const auto &p=polygon[i],&q=polygon[(i+1)%polygon.size()];
                const bool inside=p.coverage>=.35f,next=q.coverage>=.35f;
                if(inside)clipped[count++]=p;
                if(inside!=next) {
                    const float t=(.35f-p.coverage)/(q.coverage-p.coverage);
                    Point r;r.coverage=.35f;r.vertex.position=glm::mix(p.vertex.position,q.vertex.position,t);
                    r.vertex.normal=glm::normalize(glm::mix(p.vertex.normal,q.vertex.normal,t));
                    r.vertex.uv=glm::mix(p.vertex.uv,q.vertex.uv,t);r.vertex.uv1=glm::mix(p.vertex.uv1,q.vertex.uv1,t);
                    r.vertex.tangent.w=reference;r.vertex.tangent.y=lower;clipped[count++]=r;
                }
            }
            for(unsigned i=1;i+1<count;++i)
                for(const auto *v:{&clipped[0].vertex,&clipped[i].vertex,&clipped[i+1].vertex})mesh.vertices.push_back(*v);
            // Close only exposed outlines, including the finite region edge.
            // Opaque terrain naturally hides these faces; no tiled voxel walls.
            for(unsigned i=0;i<count;++i){
                const auto &p=clipped[i],&q=clipped[(i+1)%count];
                if(glm::length(q.vertex.uv-p.vertex.uv)<1e-5f)continue;
                auto edge=[&](int axis,float value){return std::abs(p.vertex.uv[axis]-value)<1e-5f&&std::abs(q.vertex.uv[axis]-value)<1e-5f;};
                if(!((p.coverage<.351f&&q.coverage<.351f)||
                     (!field.ContainsColumn(x-1,z)&&edge(0,x*h))||
                     (!field.ContainsColumn(x+1,z)&&edge(0,(x+1)*h))||
                     (!field.ContainsColumn(x,z-1)&&edge(1,z*h))||
                     (!field.ContainsColumn(x,z+1)&&edge(1,(z+1)*h))))continue;
                auto pTop=p.vertex,qTop=q.vertex,pBottom=p.vertex,qBottom=q.vertex;
                const auto outward=glm::normalize(glm::cross(qTop.position-pTop.position,field.rotation*glm::vec3(0,1,0)));
                pBottom.position=field.origin+field.rotation*glm::vec3(pTop.uv.x,Interpolate(field,pTop.uv.x,pTop.uv.y,reference,layer).bottom,pTop.uv.y);
                qBottom.position=field.origin+field.rotation*glm::vec3(qTop.uv.x,Interpolate(field,qTop.uv.x,qTop.uv.y,reference,layer).bottom,qTop.uv.y);
                for(auto* v:{&pTop,&qTop,&pBottom,&qBottom}){v->normal=outward;v->tangent.z=1;}
                pBottom.tangent.x=qBottom.tangent.x=0;
                for(const auto* v:{&pBottom,&qBottom,&qTop,&pBottom,&qTop,&pTop})mesh.vertices.push_back(*v);
            }
        }
        if constexpr(indexed) {
            if(!interior && !mesh.indices.empty())
                for(auto i=first;i<mesh.vertices.size();++i)mesh.indices.push_back(i);
        }
    };
    if (jobs && sources.size() >= 1024 && subdivisions >= 3 && !jobs->IsShutDown()) {
        // Parallel interpolation only. A bounded batch keeps each patch's
        // 5x5 layer selection and corner samples alive until the owner emits
        // clipped triangles and curtains in the original column/run order.
        constexpr std::size_t batch = 256;
        std::array<const Patch*,batch> pending;
        std::vector<PatchData> data(batch);
        std::size_t count = 0;
        auto flush = [&] {
            jobs->ParallelFor(count, 8, Detail::WaterLanes, [&](std::size_t i) {
                prepare(*pending[i], data[i]);
            }, "Water surface samples");
            for (std::size_t i = 0; i < count; ++i)
                emit(*pending[i], data[i]);
            count = 0;
        };
        for (const auto &column : columns)
            for (const auto &patch : column) {
                pending[count++] = &patch;
                if (count == batch)
                    flush();
            }
        if (count)
            flush();
    } else {
        PatchData data;
        for (const auto &column : columns)
            for (const auto &patch : column) {
                prepare(patch, data);
                emit(patch, data);
            }
    }
    return mesh;
}
MeshData BuildPoolSurface(const SurfaceField &field,unsigned subdivisions,JobSystem *jobs) {
    return BuildSurface<false>(field,subdivisions,jobs);
}
MeshData BuildPoolRenderSurface(const SurfaceField &field,unsigned subdivisions,JobSystem *jobs) {
    return BuildSurface<true>(field,subdivisions,jobs);
}
MeshData BuildPoolSurface(const Grid &grid){return BuildPoolSurface(BuildSurfaceField(grid));}
} // namespace JudasWater
