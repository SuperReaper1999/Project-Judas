#pragma once
#include "RoadGeometry.h"


namespace RoadSpline {
enum Layout { Route, Tee, Cross, Circle, Merge, Split, Turnout };
inline constexpr const char* layouts[]={"Spline","T-junction","Crossroads","Roundabout","Lane merge","Lane split","Railway switch"};
struct Port {
    glm::vec3 position, outward;
    float width;
    int kind;
};
struct Movement {
    unsigned from, to;
    std::vector<glm::vec3> path;
};
struct Network {
    std::vector<Port> ports;
    std::vector<Movement> moves;
    std::vector<std::pair<glm::vec3,glm::vec3>> outline;
};
inline bool Connectable(const Port& a,const Port& b){
    return a.kind==b.kind && std::abs(a.width-b.width)<.001f &&
           glm::distance(a.position,b.position)<.001f && glm::dot(a.outward,b.outward)<-.99999f;
}

// Split the deck by each marking in the junction plane. The painted and
// asphalt areas partition the same surface, even with a distant near plane.
struct Deck {
    using V=glm::vec2;
    using Polygon=std::vector<V>;
    std::vector<Polygon> faces,paint;
    static float cross(V a,V b){return a.x*b.y-a.y*b.x;}
    static std::pair<V,V> bounds(const Polygon& p){
        V lo=p.front(),hi=lo;
        for(auto v:p){lo=glm::min(lo,v);hi=glm::max(hi,v);}
        return {lo,hi};
    }
    void bake(std::array<MeshData,4>& parts,glm::vec3 origin,glm::vec3 side,glm::vec3 forward){
        auto emit=[&](const Polygon& p,unsigned slot){
            auto& mesh=parts[slot];
            for(size_t i=2;i<p.size();++i){
                if(cross(p[i-1]-p[0],p[i]-p[0])<=1e-8f)continue;
                for(auto q:{p.front(),p[i-1],p[i]}){
                    MeshVertex v;
                    v.position=origin+side*q.x+forward*q.y;
                    v.normal={0,1,0};v.tangent=glm::vec4(side,1);v.uv=q/4.f;
                    mesh.indices.push_back(unsigned(mesh.vertices.size()));
                    mesh.vertices.push_back(v);
                }
            }
        };
        for(auto& mark:paint){
            auto [lo,hi]=bounds(mark);
            std::vector<Polygon> next;
            for(auto& face:faces){
                auto [a,b]=bounds(face);
                if(b.x<=lo.x || b.y<=lo.y || a.x>=hi.x || a.y>=hi.y){
                    next.push_back(std::move(face));continue;
                }
                // Each rejected strip stays asphalt and may receive later
                // paint. Only the final interior belongs to this marking.
                for(unsigned edge=0;edge<4 && face.size()>=3;++edge){
                    V start=mark[edge],line=mark[(edge+1)%4]-start;
                    Polygon inside,outside;
                    V prev=face.back();
                    float d=cross(line,prev-start);
                    for(auto v:face){
                        float e=cross(line,v-start);
                        if((e<0)!=(d<0)){
                            auto q=prev+(v-prev)*(d/(d-e));
                            inside.push_back(q);outside.push_back(q);
                        }
                        (e<0?outside:inside).push_back(v);
                        prev=v;d=e;
                    }
                    if(outside.size()>=3)next.push_back(std::move(outside));
                    face=std::move(inside);
                }
                emit(face,1);
            }
            faces=std::move(next);
        }
        for(auto& p:faces)emit(p,0);
    }
};

// All surfaces share the same local plane and throat endpoints. Only the
// driving surface and island enter physics. Paint is part of the same deck.
template<class Definition>
inline bool Junction(const Definition& d,Network& graph,Bend* output,std::string& error,
                     std::vector<std::array<glm::vec3,3>>* footprint=nullptr){
    using V=glm::vec2;
    auto fail=[&](const char* text){error=text;return false;};
    if(d.points.size()!=2 || d.layout<Tee || d.layout>Turnout || d.loop || d.walk!=0 || !d.model.empty())
        return fail("Use two handles and a plain, open section for a junction.");
    bool rail=d.layout==Turnout, fork=d.layout>=Merge, circle=d.layout==Circle;
    if(d.kind!=(rail?Profile::Rail:fork?Profile::Single:Profile::Two) ||
       !(d.width>=(fork?2.6f:5.f) && d.width<=(fork?6.f:12.f)))
        return fail("Check junction profile and width (roads 5-12 m, forks 2.6-6 m).");
    auto origin=d.points.front(),delta=d.points.back()-origin;
    if(!(glm::length(origin)<100000))return fail("Junction outside authoring range.");
    if(std::abs(delta.y)>.0001f)return fail("Junction handles must be level.");
    float w=d.width,h=w*.5f,L=glm::length(delta);
    if(!(L>=w*(circle?2.1f:fork?3.f:1.1f) && L<=250))
        return fail("Move the heading handle farther away (up to 250 m).");
    auto forward=delta/L,side=glm::cross(forward,glm::vec3(0,1,0));
    auto world=[&](V v,float y=0.f){return origin+side*v.x+forward*v.y+glm::vec3(0,y,0);};
    auto outline=[&](V a,V b){graph.outline.emplace_back(world(a),world(b));};
    auto port=[&](V p,V dir){
        graph.ports.push_back({world(p),side*dir.x+forward*dir.y,w,d.kind});
    };
    Deck deck;
    std::array<MeshData,4> parts;
    auto quad=[&](V a,V b,V c,V e,int slot=0,float y=0.f,bool physical=true){
        if(footprint && physical){
            footprint->push_back({world(a,y),world(b,y),world(c,y)});
            footprint->push_back({world(a,y),world(c,y),world(e,y)});
        }
        if(!output)return;
        auto add=[&](MeshData& m){
            unsigned first=unsigned(m.vertices.size());
            for(auto q:{a,b,c,e}){
                MeshVertex v;
                v.position=world(q,y);v.normal={0,1,0};v.tangent=glm::vec4(side,1);
                v.uv=q/4.f;
                m.vertices.push_back(v);
            }
            m.indices.insert(m.indices.end(),{first,first+1,first+2,first,first+2,first+3});
        };
        if(slot==0)deck.faces.push_back({a,b,c,e});
        else if(slot==1)deck.paint.push_back({a,b,c,e});
        else add(parts[slot]);
        if(physical)add(output->surface);
    };
    auto stripe=[&](V a,V b,float width=2*Markings::HalfPaint,int slot=1,float y=0.f){
        auto s=glm::normalize(V(b.y-a.y,a.x-b.x))*(width*.5f);
        quad(a-s,a+s,b+s,b-s,slot,y,false);
        if(!output || slot<2)return;
        auto& m=parts[slot];
        auto wall=[&](V start,V end){
            unsigned first=unsigned(m.vertices.size());
            auto tangent=glm::normalize(world(end)-world(start));
            float bottom=slot==2?.13f:0.f;
            for(auto q:{world(start,bottom),world(end,bottom),world(end,y),world(start,y)}){
                MeshVertex v;
                v.position=q;v.normal=glm::cross(tangent,glm::vec3(0,1,0));
                v.tangent=glm::vec4(tangent,1);
                v.uv={glm::dot(q-origin,tangent),q.y-origin.y};
                m.vertices.push_back(v);
            }
            m.indices.insert(m.indices.end(),{first,first+1,first+2,first,first+2,first+3});
        };
        wall(a+s,b+s);wall(b-s,a-s);
        if(slot==3){wall(a-s,a+s);wall(b+s,b-s);}
    };
    if(fork){
        // Smooth lateral divergence with a shared bed up to the frog.
        float offset=rail?1.5f*w:.8f*w;
        float split=-1;
        auto axis=[&](int branch,float t){
            float f=glm::smoothstep(.2f,.9f,t);
            if(t==split)return V((rail?h:0.f)+(branch?h:-h),L*(2*t-1));
            return V((branch?1.f:rail?0.f:-1.f)*offset*f,L*(2*t-1));
        };
        port({0,-L},{0,-1});
        for(int j=0;j<2;++j){
            port(axis(j,1),{0,1});
            Movement m{0,unsigned(j+1),{}};
            for(int k=0;k<=64;++k)m.path.push_back(world(axis(j,k/64.f)));
            if(d.layout!=Merge)graph.moves.push_back(m);
            if(d.layout!=Split){
                std::reverse(m.path.begin(),m.path.end());
                std::swap(m.from,m.to);
                graph.moves.push_back(m);
            }
        }
        // Insert an exact split station so the two branches meet at a point.
        float lo=.2f,hi=.9f;
        for(int i=0;i<24;++i){
            float t=(lo+hi)*.5f;
            if(axis(1,t).x-axis(0,t).x<w)lo=t;else hi=t;
        }
        split=hi;
        for(int i=0;i<96;++i){
            auto station=[&](int k){return k==48?hi:k<48?hi*k/48:hi+(1-hi)*(k-48)/48;};
            float t=station(i),u=station(i+1);
            V shift(h,0);
            if(i<48){
                auto mid=[&](float v){return .5f*(axis(0,v)+axis(1,v));};
                quad(axis(0,t)-shift,mid(t),mid(u),axis(0,u)-shift);
                quad(mid(t),axis(1,t)+shift,axis(1,u)+shift,mid(u));
            }
            for(int j=0;j<2;++j){
                V a=axis(j,t),b=axis(j,u),outer=(j?1.f:-1.f)*shift;
                if(i>=48)quad(a-shift,a+shift,b+shift,b-shift);
                outline(a+outer,b+outer);
                if(i>=48)outline(a-outer,b-outer);
                if(rail){
                    if(j && u<=.2f)continue;
                    for(float x:{-.75f,.75f})
                        stripe(a+V(x,0),b+V(x,0),.075f,2,j?.281f:.28f);
                }else{
                    stripe(a+outer*.88f,b+outer*.88f);
                    if(i>=48)stripe(a-outer*.88f,b-outer*.88f);
                }
            }
        }
        if(!rail){
            auto arrow=[&](V p,float sign){
                V v(0,sign);
                stripe(p-v,p+v,.15f);
                for(float side:{-.43f,.43f})stripe(p+v,p+V(side,.4f*sign),.15f);
            };
            float sign=d.layout==Merge?-1.f:1.f;
            arrow(axis(0,.105f),sign);
            arrow(axis(0,.94f),sign);
            arrow(axis(1,.94f),sign);
        }
        if(rail){
            if(!(d.spacing>=.25f && d.spacing<=100))return fail("Invalid sleeper spacing.");
            for(float s=d.spacing*.5f;s<2*L;s+=d.spacing){
                V a=axis(0,s/(2*L)),b=axis(1,s/(2*L));
                if(b.x-a.x<2.6f)stripe(a-V(1.25f,0),b+V(1.25f,0),.22f,3,.13f);
                else for(V v:{a,b})stripe(v-V(1.25f,0),v+V(1.25f,0),.22f,3,.13f);
            }
        }
    }else{
        constexpr float quarter=1.57079632679f;
        V dirs[]={{0,-1},{1,0},{0,1},{-1,0}};
        unsigned count=d.layout==Tee?3:4;
        float throat=circle?1.6f*w:h;
        if(d.layout==Tee)stripe({-h+Markings::Margin,-h},{-h+Markings::Margin,h});
        if(!circle)quad({-h,-h},{h,-h},{h,h},{-h,h});
        for(unsigned i=0;i<count;++i){
            V f=dirs[i],r(f.y,-f.x);
            port(f*L,f);
            if(circle){
                for(int k=-5;k<5;++k){
                    auto lip=[&](int j,float radius){return f*radius+r*(h*(j/5.f));};
                    quad(lip(k,throat),lip(k+1,throat),lip(k+1,L),lip(k,L));
                }
            }else quad(f*throat-r*h,f*throat+r*h,f*L+r*h,f*L-r*h);
            for(float x:{-h,h}){
                outline(f*throat+r*x,f*L+r*x);
                float edge=x-std::copysign(Markings::Margin,x);
                stripe(f*throat+r*edge,f*L+r*edge);
            }
            stripe(f*(throat+Markings::MouthGap),f*L);
            if(circle){
                float radius=std::hypot(throat,h),angle=std::atan2(h,throat);
                auto arc=[&](float a){return f*std::cos(a)-r*std::sin(a);};
                float inner=throat-w;
                for(int k=0;k<24;++k){
                    auto section=[&](int n){
                        float a=n<=5?angle*n/5:n>=19?quarter-angle*(24-n)/5:angle+(quarter-2*angle)*(n-5)/14;
                        auto dir=arc(a);
                        if(n==24)dir=-r;
                        auto outer=n<=5?f*throat-r*(h*(n/5.f)):
                                   n>=19?-r*throat+f*(h*((24-n)/5.f)):dir*radius;
                        return std::pair{dir*inner,outer};
                    };
                    auto [a,b]=section(k);
                    auto [c,e]=section(k+1);
                    quad(a,b,e,c);
                    outline(a,c);
                    if(k>=5 && k<19)outline(b,e);
                    stripe(a*1.05f,c*1.05f);
                    if(output){
                        // Vertical kerb and a raised, solid island.
                        for(auto* m:{&parts[2],&output->surface}){
                            unsigned base=unsigned(m->vertices.size());
                            for(auto q:{world(a),world(c),world(c,.18f),world(a,.18f),world({},.18f),world(a,.18f),world(c,.18f)}){
                                MeshVertex v;
                                v.position=q;v.normal=glm::normalize(side*(a.x+c.x)+forward*(a.y+c.y));
                                v.tangent=glm::vec4(glm::normalize(world(c)-world(a)),1);
                                if(m->vertices.size()-base>=4){
                                    v.normal={0,1,0};v.tangent=glm::vec4(side,1);
                                    v.uv={glm::dot(q-origin,side)/4,glm::dot(q-origin,forward)/4};
                                }
                                m->vertices.push_back(v);
                            }
                            m->indices.insert(m->indices.end(),{base,base+1,base+2,base,base+2,base+3,
                                                               base+4,base+5,base+6});
                        }
                    }
                }
            }
        }
        for(unsigned i=0;i<count;++i)for(unsigned j=0;j<count;++j)if(i!=j){
            V a=dirs[i],b=dirs[j];
            Movement m{i,j,{world(a*L),world(a*throat)}};
            if(circle){
                int steps=int((j+4-i)%4)*12;
                for(int n=0;n<=steps;++n){
                    float t=(i+n/12.f)*quarter;
                    m.path.push_back(world(V(std::sin(t),-std::cos(t))*(throat-h)));
                }
            }else for(int k=1;k<8;++k){
                float t=k/8.f;
                m.path.push_back(world((a*(1-t)*(1-t)+b*t*t)*h));
            }
            m.path.push_back(world(b*throat));
            m.path.push_back(world(b*L));
            graph.moves.push_back(std::move(m));
        }
    }
    if(output){
        deck.bake(parts,origin,side,forward);
        auto& mesh=output->visual;
        for(unsigned i=0;i<4;++i){
            auto& part=parts[i];
            MaterialDefinition m;
            m.model=MaterialModel::PBR;
            m.baseColor=glm::vec4(std::array<glm::vec3,4>{{{.075f,.081f,.087f},{.86f,.84f,.72f},
                {.42f,.43f,.44f},{.25f,.15f,.09f}}}[i],1);
            m.roughness=.82f;
            mesh.materials.push_back(m);
            if(part.indices.empty())continue;
            unsigned base=unsigned(mesh.vertices.size());
            mesh.primitives.emplace_back(unsigned(mesh.indices.size()),unsigned(part.indices.size()),i,
                                         "junction-"+std::to_string(i));
            mesh.vertices.insert(mesh.vertices.end(),part.vertices.begin(),part.vertices.end());
            for(auto index:part.indices)mesh.indices.push_back(base+index);
        }
    }
    return true;
}
}

namespace RoadSpline {
// One owned assembly. After centre and heading, outer anchors follow the
// editor port order: back, right, forward, then left for a crossroads.
inline bool GenerateRuntimeJunction(Layout layout,const std::vector<glm::vec3>& points,const Profile& profile,
                                    Bend& result,std::string& error){
    const bool cross=layout==Cross;
    if(layout!=Tee && !cross){error="Use a T or crossroads layout";return false;}
    if(points.size()!=(cross?6:5)){
        error=cross?"Crossroads require centre, heading, back, right, forward and left":
                    "T requires centre, heading, back, right and forward";
        return false;
    }
    for(auto p:points)if(!(glm::length(p)<100000)){
        error="Junction controls must be finite and within the local authoring range";return false;
    }
    const glm::dvec3 centre(points[0]);
    const auto normal=glm::cross(glm::dvec3(points[3])-centre,glm::dvec3(points[1])-centre);
    if(std::abs(normal.y)<1e-8){error="Separate the junction heading and right controls in plan";return false;}
    const glm::dvec2 grade=glm::dvec2(-normal.x,-normal.z)/normal.y;
    // Allow rounding of the authored float coordinates at the grade limit.
    if(glm::length(grade)>.08+1e-7){error="Junction deck grade must be at most 8 percent";return false;}
    auto height=[&](glm::vec3 p){
        return centre.y+glm::dot(grade,glm::dvec2(p.x-centre.x,p.z-centre.z));
    };
    for(auto p:points)if(std::abs(p.y-height(p))>.001){
        error="Junction controls must lie on one plane";return false;
    }
    auto flat=[&](glm::vec3 p){p.y=points[0].y;return p;};
    struct Handles : Profile {
        Layout layout;
        bool loop=false;
        std::vector<glm::vec3> points;
    };
    Handles handles{profile,layout,false,{points[0],flat(points[1])}};
    Network graph;
    Bend assembly;
    if(!Junction(handles,graph,&assembly,error))return false;
    assembly.junctionVertices = assembly.visual.vertices.size();
    // Both generators use the same two-lane material slot order.
    auto append=[](MeshData& dst,const MeshData& src){
        const unsigned offset=unsigned(dst.vertices.size());
        for(auto part:src.primitives){
            part.first+=unsigned(dst.indices.size());
            dst.primitives.push_back(std::move(part));
        }
        dst.vertices.insert(dst.vertices.end(),src.vertices.begin(),src.vertices.end());
        for(auto index:src.indices)dst.indices.push_back(offset+index);
    };
    float length=float(graph.ports.size())*glm::distance(points[0],flat(points[1]));
    for(size_t i=0;i<graph.ports.size();++i){
        const auto& port=graph.ports[i];
        const auto end=flat(points[i+2]);
        auto delta=end-port.position;
        float run=glm::dot(delta,port.outward);
        auto along=run*port.outward;
        if(run<2*profile.width || glm::length(delta-along)>.5f*profile.width){
            error="Extend each approach two widths past its mouth, within half a width of its axis";
            return false;
        }
        auto mid=port.position+along*.5f;
        length+=glm::distance(port.position,mid)+glm::distance(mid,end);
        if(length>256){error="Junction exceeds 256 metres of combined approaches";return false;}
        Bend arm;
        if(!Generate({port.position,mid,end},profile.width,arm,error,false,&profile))return false;
        append(assembly.surface,arm.surface);
        append(assembly.visual,arm.visual);
    }
    // Lift the joined mesh in one pass. The centre and every arm use the
    // same height function at a mouth, including the contact triangles.
    if(grade!=glm::dvec2(0)){
        const auto gx=float(grade.x),gz=float(grade.y);
        for(auto* mesh:{&assembly.surface,&assembly.visual})for(auto& v:mesh->vertices){
            v.position.y=float(height(v.position));
            const auto n=v.normal;
            v.normal=glm::normalize(glm::vec3(n.x-gx*n.y,n.y,n.z-gz*n.y));
            glm::vec3 tangent(v.tangent);
            tangent.y+=gx*tangent.x+gz*tangent.z;
            v.tangent=glm::vec4(glm::normalize(tangent),v.tangent.w);
        }
    }
    result=std::move(assembly);
    return true;
}

inline bool GenerateTee(const std::vector<glm::vec3>& points,const Profile& profile,
                        Bend& result,std::string& error){
    return GenerateRuntimeJunction(Tee,points,profile,result,error);
}
}
