// Offline, single-point, first diffuse bounce from selected static PBR boxes.
#include "AssetDatabase.h"
#include "Scene.h"
#include "SceneSerialization.h"

#include <charconv>
#include <filesystem>
#include <iostream>
#include <stdexcept>

#include "DiffuseBake.h"

static void require(bool ok, const std::string& why) {
    if(!ok) throw std::runtime_error(why);
}

int main(int argc,char** argv) try {
    require(argc>=13 && argc<=44,
        "usage: judas_diffuse_bake input.judas Assets new.judas cx cy cz hx hy hz fade pointID boxID [up to 32 boxes]");
    namespace fs=std::filesystem;
    require(!fs::exists(fs::symlink_status(argv[3])),"output must be a new file");
    Scene scene;
    std::string error;
    if(!LoadSceneFromFile(argv[1],scene,error)) throw std::runtime_error(error);
    require(scene.Settings().linearRendering,"enable linear rendering first");
    AssetDatabase db;
    db.Scan(fs::absolute(argv[2]).parent_path().string(),argv[2]);
    require(db.Problems().empty(),"repair asset database problems first");
    auto number=[](const std::string& s){
        size_t n=0;
        float x=std::stof(s,&n);
        require(n==s.size() && std::isfinite(x),"bad volume number");
        return x;
    };
    auto id=[](const std::string& text){
        SceneObjectId value=0;
        auto end=text.data()+text.size();
        auto parsed=std::from_chars(text.data(),end,value);
        require(parsed.ec==std::errc{} && parsed.ptr==end && value,"bad object ID");
        return value;
    };
    DiffuseBakeSetup setup;
    for(int i=0;i<3;++i){
        setup.centre[i]=number(argv[4+i]);
        setup.halfSize[i]=number(argv[7+i]);
    }
    setup.fade=number(argv[10]);
    setup.lamp=id(argv[11]);
    for(int i=12;i<argc;++i) setup.boxes.push_back(id(argv[i]));
    DiffuseProbe probe;
    if(!EvaluateDiffuseBake(scene,db,setup,&probe,setup.lastBake,error)) throw std::runtime_error(error);
    scene.Settings().diffuseSetup=setup;
    scene.Settings().diffuseProbe=probe;
    if(!SaveSceneToFile(scene,argv[3],error)) throw std::runtime_error(error);
    std::cout<<"Baked "<<4096<<" directions, "<<setup.boxes.size()<<" boxes\n";
    return 0;
} catch(const std::exception& e) {
    std::cerr<<"Diffuse bake: "<<e.what()<<"\n";
    return 1;
}
