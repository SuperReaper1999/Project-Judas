// Offline workshop authoring and independent reconstruction from player telemetry.
#include "Deformable.h"
#include "ModelLoader.h"
#include "SceneFingerprint.h"
#include "deformables/PanelCook.h"
#include "deformables/StructuralSkin.h"
#include <glm/gtc/quaternion.hpp>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>

namespace {
void require(bool ok, const std::string &reason) {
    if (!ok) throw std::runtime_error(reason);
}

void writeAsset(const std::string &path, const DeformableAsset &asset) {
    auto bytes = EncodeDeformableAsset(asset);
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), bytes.size());
    out.close();
    require(bool(out), path);
}

void cook(const std::string &dir) {
    auto crate = MakeFractureBlock({1,2,1}, {.8,.8,.6}, true);
    auto &joint = crate.fracture->bonds.at(0).material;
    joint.enabled = joint.connected = true;
    joint.yieldForce = 650;
    joint.maximumTranslation = .045f;
    joint.maximumAngle = .15f;
    std::string error;
    require(PrepareDeformableAsset(crate, error), error);
    writeAsset(dir + "control.judasdeform", crate);
    crate.sourceAsset = "005365d188dd46b98216fb4f0d875a12";
    require(SceneFingerprintSha256File(dir + "sleeve.obj", crate.sourceFingerprint, error), error);
    writeAsset(dir + "crate.judasdeform", crate);
    writeAsset(dir + "tag.judasdeform", MakeDeformableSheet(4, 3, .28, .16, 1));
}

// Match duplicated render corners by rest position. The sleeve has 3 rings
// of 4 vertices and 20 outward triangles. Each edge must occur in both directions.
using Key = std::array<float,3>;
Key key(glm::vec3 p) { return {p.x,p.y,p.z}; }
void verify(const std::string &dir) {
    std::ifstream in(dir + "crate.judasdeform", std::ios::binary);
    auto asset = std::make_shared<DeformableAsset>();
    std::string error;
    require(DecodeDeformableAsset({std::istreambuf_iterator<char>(in),{}}, *asset, error), error);
    require(asset->fracture && asset->fracture->parts.size()==2 &&
            asset->fracture->bonds.size()==1 && asset->fracture->bonds[0].material.connected,
            "expected two protected sections");
    MeshData source, rest, mesh, gpu;
    StructuralSkin skin;
    std::string hash;
    require(SceneFingerprintSha256File(dir+"sleeve.obj",hash,error) && hash==asset->sourceFingerprint,
            "stale sleeve");
    require(LoadModelMesh(dir+"sleeve.obj",source,error) &&
            SelectDeformablePanelRegion(source,"",rest,error) && skin.Bind(*asset,rest,error,true), error);
    DeformableInstance sim;
    sim.Initialize(asset, {}, glm::dmat4(1), 1);
    skin.BuildGpuMesh(sim,gpu);
    require(gpu.indices.size()==60 && gpu.vertices.size()==60,"unexpected sleeve");
    std::map<std::pair<Key,Key>,int> edges;
    for (unsigned i=0;i<60;++i) {
        auto a=key(gpu.vertices.at(gpu.indices[i]).position);
        auto b=key(gpu.vertices.at(gpu.indices[i/3*3+(i+1)%3]).position);
        ++edges[{a,b}];
    }
    require(edges.size()==60,"duplicate directed edge");
    for (auto &entry:edges)
        require(edges.count({entry.first.second,entry.first.first})==1,"open sleeve");
    float maxGap=0, maxDelta=0, minRatio=1, maxRatio=1;
    unsigned samples=0;
    while (std::cin >> std::ws && !std::cin.eof()) {
        sim.previous=sim.positions;
        for (const auto &part:asset->fracture->parts) {
            glm::dvec3 p;
            glm::dquat q;
            require(bool(std::cin>>p.x>>p.y>>p.z>>q.w>>q.x>>q.y>>q.z) &&
                    std::abs(glm::length(q)-1)<1e-4,"invalid pose");
            for (auto n:part.nodes)
                sim.positions[n]=p+q*(asset->nodes[n]-part.proxyCenter);
        }
        if (!samples++) sim.previous=sim.positions;
        for (double alpha:{.5,1.}) {
            skin.Map(sim,alpha,mesh);
            std::vector<glm::mat4> palette;
            skin.Palette(sim,alpha,palette);
            std::map<Key,glm::vec3> seen;
            require(mesh.indices==gpu.indices,"changed topology");
            for (unsigned i=0;i<60;++i) {
                auto p=mesh.vertices.at(i).position;
                auto a=gpu.vertices[i].position;
                auto &v=gpu.skinVertices.at(i);
                glm::vec4 probe(0);
                for (unsigned k=0;k<4;++k)
                    probe+=v.weights[k]*palette.at(v.joints[k])*glm::vec4(a,1);
                auto gap=glm::length(seen.emplace(key(a),p).first->second-p);
                auto delta=glm::length(glm::vec3(probe)-p);
                require(gap<1e-6f && delta<1e-5f,"split corner or palette disagreement");
                maxGap=std::max(maxGap,gap);
                maxDelta=std::max(maxDelta,delta);
                auto j=i/3*3+(i+1)%3;
                float ratio=glm::length(p-mesh.vertices[j].position)/glm::length(a-gpu.vertices[j].position);
                require(ratio>.80f && ratio<1.20f,"edge outside handling envelope");
                minRatio=std::min(minRatio,ratio);
                maxRatio=std::max(maxRatio,ratio);
            }
            for (unsigned i=0; i<60; i+=3) {
                auto normal = [i](const MeshData &m) {
                    auto a=m.vertices.at(i).position;
                    return glm::cross(m.vertices.at(i+1).position-a, m.vertices.at(i+2).position-a);
                };
                auto n=normal(gpu);
                // This upright drop has no intentional tumble.
                require(glm::dot(n,normal(mesh))>.65f*glm::dot(n,n), "collapsed or inverted face");
            }
            require(seen.size()==12,"wrong number of sleeve vertices");
        }
    }
    require(samples>0,"no poses");
    std::cout<<"poses="<<samples<<" maxGap="<<maxGap<<" paletteDelta="<<maxDelta
             <<" edgeRatio=["<<minRatio<<","<<maxRatio<<"]\n";
}
}

int main(int argc,char **argv) try {
    require(argc==3,"usage: judas_drop_skin cook|verify assets-directory");
    std::string dir=std::string(argv[2])+"/";
    if (std::string(argv[1])=="cook") cook(dir);
    else if (std::string(argv[1])=="verify") verify(dir);
    else throw std::runtime_error("unknown operation");
    return 0;
} catch(const std::exception &e) {
    std::cerr<<e.what()<<"\n";
    return 1;
}
