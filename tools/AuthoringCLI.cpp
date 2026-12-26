#include "AuthoringCLI.h"
#include "ContentReferences.h"
#include "NamedAuthoring.h"
#include "AuthoringDocument.h"
#include "WorldBuilder.h"
#include "Project.h"
#include "SceneSerialization.h"
#include "Scene.h"
#include "RuntimeUI.h"
#include "ScriptSystem.h"
#include "../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <regex>
#include <set>
#include <string_view>
using J=nlohmann::ordered_json;

namespace {
std::string read(const std::string& p){std::ifstream f(p,std::ios::binary);
if(!f)throw std::runtime_error("cannot read "+p);
std::ostringstream s;
s<<f.rdbuf();
return s.str();
}
std::string named(const std::string& text,const std::string& kind){
    std::string result,error,legacy=text;

    if(kind=="recipe"){WorldRecipe r;
if(!ParseWorldRecipe(text,r,error))throw std::runtime_error(error);
return SerializeWorldRecipe(r);
}
    if(IsNamedDocument(text)&&!NamedToLegacy(text,kind,legacy,error))throw std::runtime_error(error);

    if(!LegacyToNamed(legacy,kind,result,error))throw std::runtime_error(error);

    return result;

}
SceneObjectId objectId(std::string_view token) {
    SceneObjectId id = kInvalidSceneObjectId;
    const auto end = token.data() + token.size();
    const auto parsed = std::from_chars(token.data(), end, id);
    if (parsed.ec != std::errc{} || parsed.ptr != end || id == kInvalidSceneObjectId)
        throw std::runtime_error("expected a nonzero unsigned decimal scene object ID");
    return id;
}

// Resolve against the same normalized snapshot that will be validated and
// published. Erasing one record preserves the reference rules of --patch.
void removeObject(J& scene, SceneObjectId id) {
    auto& objects = scene.at("data").at("objects");
    const auto target = std::find_if(objects.begin(), objects.end(), [id](const J& object) {
        return object.at("id") == id;
    });
    if (target == objects.end())
        throw std::runtime_error("scene object ID not found: " + std::to_string(id));
    objects.erase(target);
}
J transformVector(const std::string& field, const char* argument) {
    auto vector = J::parse(argument, nullptr, false);
    if (!vector.is_array() || vector.size() != (field == "rotation" ? 4u : 3u) ||
        !std::all_of(vector.begin(), vector.end(), [](const J& n) { return n.is_number(); }))
        throw std::runtime_error("invalid numeric vector for --" + field);
    if (field == "rotation") {
        // The runtime normalizes rotations in native float arithmetic.
        float normSquared = 0;
        for (const auto& component : vector) {
            const float value = component.get<float>();
            normSquared += value * value;
        }
        if (!(normSquared > 0) || !std::isfinite(normSquared))
            throw std::runtime_error("rotation must have a finite, nonzero squared length");
    }
    return vector;
}
void addObject(J& scene, const std::string& input, SceneObjectId id, const std::string& name,
               const J& options) {
    if (name.find_first_not_of(" \t\r\n") == std::string::npos)
        throw std::runtime_error("object name must not be blank");
    // Both the ID and its successor must reopen through the native scene reader.
    if (id >= std::numeric_limits<int64_t>::max())
        throw std::runtime_error("scene object ID leaves no representable next-id");

    const auto next = scene.at("data").at("settings").at("next-id").get<SceneObjectId>();
    if (id < next) {
        // A gap in the live object list can still belong to a prefab child.
        Scene original;
        std::string error;
        if (!LoadSceneFromString(input, original, error)) throw std::runtime_error(error);
        if (original.Find(id)) throw std::runtime_error("duplicate object id " + std::to_string(id));
        for (const auto& object : original.Objects())
            for (const auto& mapping : object.prefabIds)
                if (mapping.second == id) throw std::runtime_error("scene object ID is reserved by a prefab");
    }

    J fields = {{"position",{0,0,0}}, {"rotation",{1,0,0,0}}, {"scale",{1,1,1}}};
    fields.update(options);
    const J object = {{"id",id}, {"name",name}, {"fields",fields}};
    J patch = J::array({{{"op","add"}, {"path","/data/objects/-"}, {"value",object}}});
    if (id >= next)
        patch.push_back({{"op","replace"}, {"path","/data/settings/next-id"}, {"value",id + 1}});
    scene = scene.patch(patch);
}
bool valid(const std::string& text,const std::string& kind,std::string& error){if(kind=="recipe"){WorldRecipe r;
return ParseWorldRecipe(text,r,error);
}return ValidateAuthoredDocument(text,kind,error);
}
}
int RunAuthoringCLI(int argc,char** argv){
    if(argc<2)return -1;

    std::string command=argv[1];

    if(command!="--validate"&&command!="--inspect"&&command!="--convert"&&command!="--edit"&&command!="--patch"&&command!="--remove-object"&&command!="--add-object"&&command!="--diff"&&command!="--create"&&command!="--references"&&command!="--dependencies")return -1;

    try{
        const bool adding = command == "--add-object";
        if (adding && (argc < 7 || std::string_view(argv[2]) != "scene"))
            throw std::runtime_error("--add-object scene input output object-id name [--position JSON] [--rotation JSON] [--scale JSON] [--parent ID] [--overwrite] [--dry-run]");
        const bool removing = command == "--remove-object";
        if (removing && (argc < 6 || std::string_view(argv[2]) != "scene"))
            throw std::runtime_error("--remove-object scene input output object-id [--overwrite] [--dry-run]");
        if(argc<4)throw std::runtime_error("--validate|--inspect kind file; --convert kind input output named|legacy; --edit kind input output /pointer JSONvalue; --patch kind input output patch.json; --diff kind left right; --create kind output; --references|--dependencies kind file. Publication requires --overwrite for existing destinations; --dry-run never writes.");

        std::string kind=argv[2],error;
bool overwrite=false,dry=false;

        J objectOptions = J::object();
        for (int i = adding ? 7 : removing ? 6 : 4; i < argc; ++i) {
            const std::string_view flag = argv[i];
            if (flag == "--overwrite") overwrite = true;
            else if (flag == "--dry-run") dry = true;
            else if (adding && (flag == "--position" || flag == "--rotation" || flag == "--scale" || flag == "--parent")) {
                const std::string key(flag.substr(2));
                if (++i == argc || objectOptions.contains(key))
                    throw std::runtime_error("missing or repeated " + std::string(flag));
                objectOptions[key] = key == "parent" ? J(objectId(argv[i])) : transformVector(key, argv[i]);
            } else if (adding || removing)
                throw std::runtime_error("unknown " + command.substr(2) + " option: " + std::string(flag));
        }
        if(command=="--validate"){if(!valid(read(argv[3]),kind,error))throw std::runtime_error(std::string(argv[3])+": "+error);
std::cout<<"valid "<<kind<<" "<<argv[3]<<'\n';
return 0;
}
        if(command=="--inspect"){std::cout<<named(read(argv[3]),kind);
return 0;
}
        if(command=="--diff"){if(argc!=5)throw std::runtime_error("--diff kind left right");
auto a=J::parse(named(read(argv[3]),kind)),b=J::parse(named(read(argv[4]),kind));
std::cout<<J::diff(a,b).dump(2)<<'\n';
return 0;
}
        if(command=="--dependencies"){
            std::set<AssetId> ids;if(!DirectDocumentAssets(kind,read(argv[3]),ids,error))throw std::runtime_error(error);
            for(const auto& id:ids)std::cout<<id<<'\n';
            std::cout<<"Typed direct asset references; dynamic script IDs use M38 all-registered asset policy. Use --build-project for complete export validation.\n";return 0;

        }
        if(command=="--references"){
            if(kind!="scene"&&kind!="prefab")throw std::runtime_error("references requires scene or prefab");

            Scene scene;
if(!LoadSceneFromFile(argv[3],scene,error))throw std::runtime_error(error);

            auto ref=[](SceneObjectId from,SceneObjectId to,const char* field){if(to)std::cout<<from<<" / "<<field<<" -> "<<to<<'\n';
};

            for(auto& o:scene.Objects()){ref(o.id,o.parent,"parent");
if(o.socket)ref(o.id,o.socket->target,"socket");
if(o.render)ref(o.id,o.render->textureCamera,"textureCamera");
if(o.joint){ref(o.id,o.joint->bodyA,"bodyA");
ref(o.id,o.joint->bodyB,"bodyB");
}if(o.deformable)for(auto& a:o.deformable->attachments)ref(o.id,a.target,"attachment");
for(auto& slot:o.scripts)for(auto target:ScriptSystem::PropertyEntities(slot.properties))ref(o.id,target,"script");
}return 0;

        }
        std::string destination=command=="--create"?argv[3]:(argc>4?argv[4]:"");
        if(destination.empty())throw std::runtime_error("missing destination");
        const bool existed=std::filesystem::exists(destination);
        const auto expected=existed?read(destination):"";
        std::string text,inputPath,inputBytes;

        if(command=="--create"){
            destination=argv[3];
std::string legacy;

            if(kind=="recipe")text=SerializeWorldRecipe(WorldRecipe{});

            else {
                if(kind=="scene"||kind=="prefab"){Scene s;
s.Settings().name="New document";
if(kind=="prefab")s.CreateObject("Root");
SaveSceneToString(s,legacy);
}
                else if(kind=="project"){ProjectSettings p;
p.name="New project";

legacy=Project::SerializeToString(p);
}
                else if(kind=="ui"){UIDocument d;
UIElement e;
e.id="canvas";
e.kind=UIKind::Canvas;
d.elements.push_back(e);
legacy=SerializeUIDocument(d);
}
                else if(kind=="input")legacy=InputMap::Defaults().Serialize();

                else if(kind=="world")legacy="JudasWorld 1\nbudget 2 16 2 33554432 67108864 4194304 67108864\n";

                else throw std::runtime_error("unknown document template "+kind);

                text=named(legacy,kind);

            }
        }else{
            inputPath=argv[3];
inputBytes=read(inputPath);

            if(command=="--convert"){
                if(argc<6)throw std::runtime_error("--convert kind input output named|legacy");

                destination=argv[4];

                if(std::string(argv[5])=="named")text=named(inputBytes,kind);

                else if(std::string(argv[5])=="legacy"){text=inputBytes;
if(IsNamedDocument(text)&&!NamedToLegacy(inputBytes,kind,text,error))throw std::runtime_error(error);
}
                else throw std::runtime_error("format must be named or legacy");

            }else{
                if(argc<(command=="--edit"?7:6))throw std::runtime_error("--edit kind input output /pointer JSONvalue; --patch kind input output patch.json");

                destination=argv[4];
                if((adding || removing) && !IsNamedDocument(inputBytes))
                    throw std::runtime_error(command.substr(2) + " requires a named scene; use --convert scene INPUT COPY named");
                auto j=J::parse(named(inputBytes,kind));

                if(adding) addObject(j,inputBytes,objectId(argv[5]),argv[6],objectOptions);
                else if(removing) removeObject(j,objectId(argv[5]));
                else if(command=="--patch"){auto patch=J::parse(read(argv[5]));
if(!patch.is_array()||patch.size()>256)throw std::runtime_error("patch requires at most 256 operations");
for(auto& op:patch){std::string action=op.at("op");
if(action!="add"&&action!="replace"&&action!="remove"&&action!="test")throw std::runtime_error("supported patch operations: add/replace/remove/test");
}j=j.patch(patch);
}
                else {auto pointer=J::json_pointer(argv[5]);
if(!j.contains(pointer))throw std::runtime_error("unknown field path "+std::string(argv[5]));
j[pointer]=J::parse(argv[6]);
}
                text=j.dump(2)+"\n";

            }
        }

        if(!valid(text,kind,error))throw std::runtime_error(destination+": "+error);

        if(dry){std::cout<<"validated dry run; no publication\n";
return 0;
}
        if(existed&&!overwrite)throw std::runtime_error("destination exists; use --overwrite after review");

        if(!inputPath.empty()&&read(inputPath)!=inputBytes)throw std::runtime_error("input changed externally during validation");

        if(!PublishAuthoringOutputs((std::filesystem::path(destination).parent_path()/".authoring-recovery").string(),{{destination,text,expected,existed}},error))throw std::runtime_error(error);

        std::cout<<"wrote "<<destination<<'\n';
return 0;

    }catch(const std::exception& e){std::cerr<<"authoring: "<<e.what()<<'\n';
return 1;
}
}
