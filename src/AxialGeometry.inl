// Included by CollisionGeometry.cpp to share the mesh BVH and witness policy.
// A cylinder is a disk extruded along +Y. A capsule is a segment dilated by
// a ball. Only the support query sees these definitions, never a render mesh.
namespace axial {
using V = glm::dvec3;
using M = glm::dmat3;
double norm2(V v) { return glm::dot(v,v); }
V direction(V v,V fallback=V(1,0,0)) {
    double n=norm2(v);
    return n>0 ? v/std::sqrt(n) : fallback;
}

struct Solid {
    const Shape &shape;
    M axes;
    V center;
    const V *triangle=nullptr;

    V support(V d) const {
        if (triangle) {
            int best=0;
            for(int i=1;i<3;++i)
                if(glm::dot(triangle[i]-triangle[best],d)>0) best=i;
            return triangle[best];
        }
        V u=glm::transpose(axes)*d;
        if(shape.type==ShapeType::Box)
            return center+axes*(glm::sign(u)*V(shape.halfExtents));
        if(shape.type==ShapeType::ConvexHull) {
            const auto &vertices=shape.asset->vertices;
            V best=vertices.front();
            for(V p:vertices) if(glm::dot(p-best,u)>0) best=p;
            return center+axes*best;
        }
        if(shape.type==ShapeType::Sphere) return center+direction(d)*double(shape.radius);
        V end=center+axes[1]*(glm::sign(u.y)*shape.halfHeight);
        if(shape.type==ShapeType::Capsule) return end+direction(d)*double(shape.radius);
        if(shape.type!=ShapeType::Cylinder) throw std::invalid_argument("invalid axial support partner");
        return end+axes*direction(V(u.x,0,u.z),V(0))*double(shape.radius);
    }
};

// Support vertices retain the corresponding two witnesses. The closest point
// of their convex hull is an upper bound. The opposing support plane gives a
// lower bound for conservative advancement, including near a grazing root.
struct Vertex { V p,a,b; };
Vertex support(const Solid& a,const Solid& b,V d) {
    const V x=a.support(d),y=b.support(-d);
    return {x-y,x,y};
}
struct Simplex {
    Vertex v[4];
    int count=0;
    V x{},y{},p{};
    void closest() {
        double best=INFINITY;
        int mask=0;
        auto consider=[&](int i,int j,int k,double u,double w) {
            const double t=1-u-w;
            if(t<0||u<0||w<0) return;
            V q=t*v[i].p+u*v[j].p+w*v[k].p;
            const double d=norm2(q);
            if(d>=best) return;
            best=d; p=q;
            x=t*v[i].a+u*v[j].a+w*v[k].a;
            y=t*v[i].b+u*v[j].b+w*v[k].b;
            mask=(t>0?1<<i:0)|(u>0?1<<j:0)|(w>0?1<<k:0);
        };
        if(count==4) {
            M m(v[1].p-v[0].p,v[2].p-v[0].p,v[3].p-v[0].p);
            if(glm::determinant(m)!=0) {
                V b=glm::inverse(m)*(-v[0].p);
                if(glm::all(glm::greaterThanEqual(b,V(0))) && b.x+b.y+b.z<=1) {
                    p=V(0);return;
                }
            }
        }
        for(int i=0;i<count;++i) {
            consider(i,i,i,0,0);
            for(int j=i+1;j<count;++j) {
                V a=v[i].p,e=v[j].p-a;
                if(norm2(e)>0) consider(i,j,i,-glm::dot(a,e)/norm2(e),0);
                for(int k=j+1;k<count;++k) {
                    V f=v[k].p-a,n=glm::cross(e,f);
                    double d=norm2(n);
                    if(d>0) consider(i,j,k,glm::dot(glm::cross(-a,f),n)/d,
                                            glm::dot(glm::cross(e,-a),n)/d);
                }
            }
        }
        int m=0;
        for(int i=0;i<count;++i) if(mask&(1<<i)) v[m++]=v[i];
        count=m;
    }
};

GeometryDistance result(V x,V y,V normal,double gap) {
    return {true,gap<=0,gap,y,x,normal,0};
}

// Expand an enclosing simplex towards its nearest boundary. A lower
// dimensional seed may contain the origin on an edge or face. Complete it
// with independent support directions before orienting the hull outwards.
GeometryDistance penetration(const Solid& a,const Solid& b,Simplex s,double tol) {
    while(s.count<4) {
        V n(1,0,0);
        if(s.count==2) {
            V e=direction(s.v[1].p-s.v[0].p);
            n=direction(glm::cross(e,std::abs(e.x)<.7?V(1,0,0):V(0,1,0)));
        }
        if(s.count==3)
            n=direction(glm::cross(s.v[1].p-s.v[0].p,s.v[2].p-s.v[0].p));
        auto l=support(a,b,n),r=support(a,b,-n);
        const double dl=glm::dot(l.p-s.v[0].p,n),dr=glm::dot(s.v[0].p-r.p,n);
        if(std::max(dl,dr)<=tol) return result(s.x,s.y,n,0);
        s.v[s.count++]=dl>dr?l:r;
    }
    struct Face { int i,j,k; V normal; double dist; bool remove=false; };
    std::vector<Face> faces;
    std::vector<Vertex> points(s.v,s.v+4);
    std::vector<std::pair<int,int>> boundary;
    // Establish winding once. Each new triangle inherits its oriented
    // horizon edge. Independently flipping slivers against a centroid can
    // leave two neighbours traversing the same edge in the same direction.
    if(glm::dot(glm::cross(points[1].p-points[0].p,points[2].p-points[0].p),
                points[3].p-points[0].p)>0)
        std::swap(points[0],points[1]);
    auto face=[&](int i,int j,int k) {
        // Anchor the cross product on a short edge so that two almost
        // identical long vectors do not cancel as a rim converges.
        if(norm2(points[j].p-points[k].p)<norm2(points[i].p-points[j].p))
            std::tie(i,j,k)=std::make_tuple(j,k,i);
        if(norm2(points[k].p-points[i].p)<norm2(points[i].p-points[j].p))
            std::tie(i,j,k)=std::make_tuple(k,i,j);
        V p=points[i].p, n=glm::cross(points[j].p-p,points[k].p-p);
        if(norm2(n)==0) return;
        n=direction(n);
        faces.push_back({i,j,k,n,glm::dot(n,p)});
    };
    face(0,1,2);face(2,1,3);face(2,3,0);face(3,1,0);
    for(int it=0;it<96&&!faces.empty();++it) {
        // A closed triangular convex hull has at most 2V-4 faces.
        // Bound malformed horizons even for degenerate coincident features.
        if(faces.size()>2*points.size())
            throw std::runtime_error("invalid axial penetration horizon");
        auto closest=std::min_element(faces.begin(),faces.end(),[](const auto& l,const auto& r){
            return l.dist<r.dist;
        });
        auto f=*closest;
        auto w=support(a,b,f.normal);
        const double depth=glm::dot(f.normal,w.p);
        if(depth-f.dist<=tol || it==95) {
            Simplex tri{{points[f.i],points[f.j],points[f.k]},3};
            tri.closest();
            return result(tri.x,tri.y,-f.normal,-std::max(0.,f.dist));
        }
        boundary.clear();
        auto edge=[&](int i,int j) {
            auto prev=std::find(boundary.begin(),boundary.end(),std::make_pair(j,i));
            if(prev==boundary.end()) boundary.emplace_back(i,j);
            else boundary.erase(prev);
        };
        // Visible faces of a convex polytope form a disk. Flood from the
        // selected face, never cutting out isolated coplanar slivers due to
        // roundoff. A triangle touching the rim at a separate vertex must
        // wait for another shared edge or it would pinch the horizon.
        auto remove=[&](Face& t) {
            t.remove=true;
            edge(t.i,t.j);edge(t.j,t.k);edge(t.k,t.i);
        };
        remove(*closest);
        bool expanded;
        do {
            expanded=false;
            for(auto& t:faces) {
                if(t.remove || glm::dot(t.normal,w.p-points[t.i].p)<=0) continue;
                int shared=0,vertices=0;
                for(auto [i,j]:boundary) {
                    shared+=(i==t.j&&j==t.i)||(i==t.k&&j==t.j)||(i==t.i&&j==t.k);
                    vertices+=i==t.i||i==t.j||i==t.k;
                }
                if(shared==2 || (shared==1 && vertices==2)) {
                    remove(t);
                    expanded=true;
                }
            }
        } while(expanded);
        faces.erase(std::remove_if(faces.begin(),faces.end(),[](const Face& t){
            return t.remove;
        }),faces.end());
        int k=int(points.size());
        points.push_back(w);
        for(auto [i,j]:boundary) face(i,j,k);
    }
    throw std::runtime_error("axial contact lost enclosing simplex");
}

GeometryDistance distance(const Solid& a,const Solid& b,double range) {
    Simplex s;
    V d=direction(b.center-a.center);
    s.v[s.count++]=support(a,b,d);
    const double tol=1e-10*std::max(1.,glm::length(b.center-a.center));
    double lower=-INFINITY;
    V plane{};
    for(int i=0;i<80;++i) {
        s.closest();
        const double upper=glm::length(s.p);
        if(upper<=tol) return lower>0?result(s.x,s.y,plane,lower):penetration(a,b,s,tol);
        d=s.p/upper;
        auto w=support(a,b,-d);
        double gap=glm::dot(d,w.p);
        if(gap>lower){lower=gap;plane=d;}
        if(lower>range) return {};
        if(upper-lower<=tol || i==79)
            return result(s.x,s.y,plane,std::max(0.,lower));
        s.v[s.count++]=w;
    }
    throw std::runtime_error("invalid axial simplex");
}
} // namespace axial

namespace axial {
GeometryDistance parallel(const Solid& a,const Solid& b) {
    V axis=a.axes[1],delta=a.center-b.center;
    double along=glm::dot(delta,axis);
    V radial=delta-axis*along;
    double h=a.shape.halfHeight,k=b.shape.halfHeight,r=a.shape.radius,t=b.shape.radius;
    double height=std::abs(along)-h-k,side=glm::length(radial)-r-t;
    V u=direction(radial,a.axes[0]),v=along>=0?axis:-axis;
    if(height>0 && side>0)
        return result(a.center-v*h-u*r,b.center+v*k+u*t,direction(v*height+u*side),std::hypot(height,side));
    if(height>=side) {
        V x=b.center+radial*(t/(r+t))+v*k;
        return result(x+height*v,x,v,height);
    }
    double y=.5*(std::max(-k,along-h)+std::min(k,along+h));
    V x=b.center+axis*y+u*t;
    return result(x+u*side,x,u,side);
}
// Round probes include radius-zero rays. In particular, deep penetration
// on the cylinder axis has an entire circle of equally near witnesses.
GeometryDistance ballCylinder(const Solid& ball,const Solid& cylinder) {
    const V axis=cylinder.axes[1],delta=ball.center-cylinder.center;
    const double y=glm::dot(axis,delta),h=cylinder.shape.halfHeight;
    const V lateral=delta-axis*y;
    const double rho=glm::length(lateral),r=cylinder.shape.radius;
    const V u=direction(lateral,cylinder.axes[0]),v=y>=0?axis:-axis;
    const double side=rho-r,end=std::abs(y)-h;
    const bool rim=side>0 && end>0;
    const V n=rim?direction(side*u+end*v):(side>end?u:v);
    const double gap=rim?std::hypot(side,end):std::max(side,end);
    return result(ball.center-double(ball.shape.radius)*n,ball.center-gap*n,n,gap-ball.shape.radius);
}

GeometryDistance evaluate(const Solid &a,const Solid &b,double range) {
    if(a.shape.type==ShapeType::Sphere && b.shape.type==ShapeType::Cylinder)
        return ballCylinder(a,b);
    if(a.shape.type==ShapeType::Cylinder && b.shape.type==ShapeType::Sphere) {
        auto d=ballCylinder(b,a);
        std::swap(d.queryPoint,d.point);
        d.normal=-d.normal;
        return d;
    }
    if(a.shape.type==ShapeType::Cylinder && b.shape.type==ShapeType::Cylinder &&
       norm2(glm::cross(a.axes[1],b.axes[1]))==0)
        return parallel(a,b);
    if(a.shape.type==ShapeType::Capsule &&
       (b.shape.type==ShapeType::Capsule||b.shape.type==ShapeType::Sphere)) {
        V x,y,da=a.axes[1]*double(a.shape.halfHeight),db=b.axes[1]*double(b.shape.halfHeight);
        segmentPair(a.center-da,a.center+da,b.center-db,b.center+db,x,y);
        V n=direction(x-y,direction(glm::cross(a.axes[1],b.axes[1]),a.axes[0]));
        return result(x-n*double(a.shape.radius),y+n*double(b.shape.radius),n,
                      glm::length(x-y)-a.shape.radius-b.shape.radius);
    }
    return distance(a,b,range);
}
template<class F> void visit(const Solid &a,const PrimitivePose &target,double range,F emit,uint32_t feature=UINT32_MAX) {
    Solid b{target.shape,PrimitiveRotation(target),PrimitiveCenter(target)};
    if(b.shape.type==ShapeType::TriangleMesh) {
        const auto &mesh=*b.shape.asset;
        double reach=double(a.shape.halfHeight)+a.shape.radius+range;
        for(unsigned i:feature==UINT32_MAX?candidates(target,a.center,a.center,reach):std::vector<unsigned>{feature}) {
            ++stats.triangles;
            const auto &f=mesh.faces[i];
            V v[3];
            for(int j=0;j<3;++j) v[j]=b.center+b.axes*mesh.vertices[f.vertices[j]];
            if(!mesh.twoSided && glm::dot(a.center-v[0],b.axes*f.normal)<-eps) continue;
            b.triangle=v;
            auto d=distance(a,b,range);
            d.feature=i;
            if(d.valid && d.gap<=range) emit(d);
        }
    } else if(b.shape.type==ShapeType::Terrain && b.shape.terrain) {
        const V local=glm::transpose(b.axes)*(a.center-b.center);
        // The support of a flat cap can jump from its centre to the far
        // rim for a tiny slope. Also project the radial centre into the
        // finite solid (exact closest point for a constant-radius planet).
        const M toLocal=glm::transpose(b.axes);
        const auto& terrain=*b.shape.terrain;
        auto sample=terrain.Sample(glm::vec3(local));
        V x=a.support(-(b.axes*V(sample.outwardNormal)));
        sample=terrain.Sample(glm::vec3(toLocal*(x-b.center)));
        if(a.shape.type==ShapeType::Cylinder) {
            V q=glm::transpose(a.axes)*(b.center-a.center);
            const double h=a.shape.halfHeight,r=a.shape.radius;
            q.y=glm::clamp(q.y,-h,h);
            const double radial=std::hypot(q.x,q.z);
            if(radial>r) {q.x*=r/radial;q.z*=r/radial;}
            auto consider=[&](V point) {
                auto t=terrain.Sample(glm::vec3(toLocal*(point-b.center)));
                if(t.signedDistance<sample.signedDistance){x=point;sample=t;}
            };
            consider(a.center+a.axes*q);
            // A height provider can vary across either end or along the
            // barrel. Test the actual rims and waist, never rounded caps.
            for(double y:{-h,0.,h}) {
                V center=a.center+y*a.axes[1];
                consider(center);
                for(int i=0;i<8;++i) {
                    const double angle=i*0.7853981633974483;
                    consider(center+r*(cos(angle)*a.axes[0]+sin(angle)*a.axes[2]));
                }
            }
        }
        if(sample.signedDistance<=range)
            emit(result(x,b.center+b.axes*V(sample.surfacePoint),b.axes*V(sample.outwardNormal),sample.signedDistance));
    } else {
        auto d=evaluate(a,b,range);
        if(d.valid && d.gap<=range) emit(d);
    }
}
}

GeometryDistance AxialDistance(const Shape& shape,V center,const M& rotation,const PrimitivePose &target,double range,uint32_t feature) {
    GeometryDistance out;
    axial::visit({shape,rotation,center},target,range,[&](const GeometryDistance &d){
        if(!out.valid || d.gap<out.gap) out=d;
    },feature);
    return out;
}

ContactManifold AxialContacts(const PrimitivePose& a,const PrimitivePose& b,double margin) {
    if(!AxialShape(a.shape.type)) {
        auto out=AxialContacts(b,a,margin);
        for(int i=0;i<out.count;++i) {
            auto &c=out.points[i];
            c.normal=-c.normal;c.preciseNormal=-c.preciseNormal;
            std::swap(c.localAnchorA,c.localAnchorB);std::swap(c.localWitnessA,c.localWitnessB);
        }
        return out;
    }
    const axial::Solid first{a.shape,PrimitiveRotation(a),PrimitiveCenter(a)};
    ContactManifold out;
    std::vector<Contact> mesh;
    // Contact queries need no witness beyond the margin. Project on each
    // box axis, including the other columns' contributions for rounded
    // rotation matrices. max(1, |n|^2) bounds |n| for the ball and margin.
    // Keep near-boundary cases on the existing distance path. This guard
    // exceeds its 1e-10 relative tolerance and double projection roundoff
    // even after subtracting large world positions. Leave casts unchanged.
    if (a.shape.type==ShapeType::Capsule && b.shape.type==ShapeType::Box && margin>=0) {
        const auto m=PrimitiveRotation(b);
        const V center=PrimitiveCenter(b),delta=first.center-center,h=b.shape.halfExtents;
        const double gap=margin+double(a.shape.radius);
        const auto scale=glm::abs(first.center)+glm::abs(center)+h;
        const double slack=1.e-8*(1+scale.x+scale.y+scale.z+gap+double(a.shape.halfHeight));
        for(int i=0;i<3;++i){
            const auto n=m[i];
            const double d=std::abs(glm::dot(delta,n));
            if(d<=h[i]+gap) continue;
            const auto box=glm::dot(glm::abs(glm::transpose(m)*n),h);
            if (d>box+std::abs(glm::dot(first.axes[1],n))*a.shape.halfHeight+
                  gap*std::max(1.,glm::dot(n,n))+slack) return out;
        }
    }
    axial::visit(first,b,margin,[&](const GeometryDistance& d) {
        auto c=make(a,b,d.queryPoint,d.point,d.normal,d.gap);
        if(b.shape.type==ShapeType::TriangleMesh) {mesh.push_back(c);return;}
        // Select witnesses on the actual supporting disk or side generator.
        // Project only into a real opposing face, never its infinite extension.
        const auto r=PrimitiveRotation(b);
        const V center=PrimitiveCenter(b);
        int face=-1;
        if(b.shape.type==ShapeType::Box) {
            for(int k=0;k<3;++k) if(axial::norm2(glm::cross(d.normal,r[k]))<1e-16) face=k;
        } else if(b.shape.type==ShapeType::Cylinder &&
                  axial::norm2(glm::cross(d.normal,r[1]))<1e-16) face=1;
        if(face>=0) {
            const V axis=first.axes[1];
            const double h=a.shape.halfHeight,rad=a.shape.radius;
            const V normal=glm::dot(r[face],d.normal)<0?-r[face]:r[face];
            const double limit=b.shape.type==ShapeType::Box ? b.shape.halfExtents[face] : b.shape.halfHeight;
            auto add=[&](V x) {
                const double gap=glm::dot(x-center,normal)-limit;
                if(gap>margin) return;
                const V y=x-normal*gap,q=glm::transpose(r)*(y-center);
                if(b.shape.type==ShapeType::Box) {
                    for(int k=0;k<3;++k)
                        if(k!=face && std::abs(q[k])>b.shape.halfExtents[k]) return;
                } else if(std::hypot(q.x,q.z)>double(b.shape.radius)+1e-12) return;
                out.Add(make(a,b,x,y,normal,gap));
            };
            const double slope=glm::dot(axis,normal);
            if(a.shape.type==ShapeType::Cylinder && std::abs(slope)>.7071067811865476) {
                // A tilted cap has a real deepest rim point. Retain the other
                // three witnesses only at their own signed plane distances.
                const V cap=first.center-axis*std::copysign(h,slope);
                const V radial=glm::cross(axis,glm::cross(axis,normal));
                const V u=axial::direction(radial,first.axes[0]),v=glm::cross(axis,u);
                add(cap+u*rad);add(cap-u*rad);add(cap+v*rad);add(cap-v*rad);
            } else if(h>0 && std::abs(slope)<1e-9) {
                add(first.center-normal*rad+axis*h);add(first.center-normal*rad-axis*h);
            }
        }
        if(out.count<2) {
            // A lone rim sample may coincide with the original support witness.
            out.count=0;
            out.Add(c);
        }
    });
    if(!mesh.empty()) reduce(mesh,out,true);
    return out;
}
