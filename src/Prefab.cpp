#include "PowertrainAuthoring.h"
#include "ScriptSystem.h"
#include "Prefab.h"
#include "NamedAuthoring.h"
#include "SceneSerialization.h"

#include <algorithm>
#include <charconv>
#include <functional>
#include <filesystem>
#include <iomanip>
#include <set>
#include <sstream>
#include <string_view>

namespace {
void StripLink(SceneObject& o) {
    o.prefabAsset.clear(); o.prefabRoot=0; o.prefabSource=0;
    o.prefabIds.clear(); o.prefabOverrides.clear();
}
std::vector<std::string> Lines(const std::string& s) {
    std::vector<std::string> lines; std::istringstream in(s); std::string line;
    while(std::getline(in,line)) lines.push_back(line);
    return lines;
}
SceneTransform Compose(const SceneTransform& p,const SceneTransform& c) {
    SceneTransform t;
    const auto rotation=glm::normalize(p.rotation);
    t.position=p.position+rotation*(p.scale*c.position);
    t.rotation=glm::normalize(rotation*glm::normalize(c.rotation)); t.scale=p.scale*c.scale;
    return t;
}
}

std::string EncodePrefabOverrides(const PrefabProperties& p) {
    std::ostringstream out; out<<p.size();
    for(const auto& pair:p) out<<' '<<std::quoted(pair.first)<<' '<<std::quoted(pair.second);
    return out.str();
}
bool DecodePrefabOverrides(const std::string& text,PrefabProperties& p,std::string& error) {
    std::istringstream in(text); size_t count=0; PrefabProperties result;
    if(!(in>>count)||count>10000){error="invalid prefab property count";return false;}
    for(size_t i=0;i<count;++i){std::string key,value;
        if(!(in>>std::quoted(key)>>std::quoted(value))||key.empty()||key.find_first_of(" \t\r\n")!=std::string::npos||
           value.find_first_of("\r\n")!=std::string::npos||!result.emplace(key,value).second){error="invalid/duplicate prefab property";return false;}
    }
    in>>std::ws; if(!in.eof()){error="trailing prefab property data";return false;}
    p=std::move(result);return true;
}
PrefabProperties ObjectProperties(const SceneObject& object) {
    auto o=object;StripLink(o);o.parent=0;
    std::string text;WriteSceneObjectBlock(o,text); PrefabProperties p;
    std::ostringstream name;name<<std::quoted(o.name);p["_name"]=name.str();
    std::map<std::string,unsigned> repeated;
    for(const auto& line:Lines(text)){
        std::istringstream in(line);std::string key;in>>key;
        if(key.empty()||key=="object"||key=="end")continue;
        std::string value;std::getline(in,value);auto first=value.find_first_not_of(" \t");
        if(key=="body.compound-box"||key=="body.fluid-cavity")key+="."+std::to_string(repeated[key]++);
        p[key]=first==std::string::npos?"":value.substr(first);
    }
    return p;
}
bool ApplyObjectProperties(SceneObject& o,const PrefabProperties& properties,std::string& error) {
    auto p=ObjectProperties(o);
    for(const auto& pair:properties){
        // A removed component removes its complete serialized block. Added
        // components supply their normal header and fields through the same map.
        if(pair.second=="@remove"){
            for(auto it=p.begin();it!=p.end();){
                if(it->first==pair.first||it->first.rfind(pair.first+".",0)==0)it=p.erase(it);else++it;
            }
        }else p[pair.first]=pair.second;
    }
    std::string text="object "+std::to_string(o.id)+" "+p["_name"]+"\n";
    // Override keys are persisted as decimal indices. Map order puts .10 before
    // .2, but legacy compound children derive their identity from row position.
    for(auto it=p.begin();it!=p.end();){
        const auto& key=it->first;
        if(key=="_name"){++it;continue;}
        const std::string_view prefix=key.rfind("body.compound-box.",0)==0 ? "body.compound-box." :
                                     key.rfind("body.fluid-cavity.",0)==0 ? "body.fluid-cavity." : "";
        if(prefix.empty()){
            text+="  "+key+" "+it->second+"\n";
            ++it;
            continue;
        }
        std::map<unsigned,const std::string*> rows;
        while(it!=p.end() && it->first.rfind(prefix,0)==0){
            unsigned row=0;
            const auto* end=it->first.data()+it->first.size();
            const auto parsed=std::from_chars(it->first.data()+prefix.size(),end,row);
            if(parsed.ec!=std::errc{}||parsed.ptr!=end||!rows.emplace(row,&it->second).second){
                error="invalid repeated prefab property: "+it->first;
                return false;
            }
            ++it;
        }
        const std::string field(prefix.substr(0,prefix.size()-1));
        for(const auto& row:rows)text+="  "+field+" "+*row.second+"\n";
    }
    text+="end\n";auto lines=Lines(text);size_t index=0;SceneObject parsed;
    if(!ParseSceneObjectBlock(lines,index,parsed,error))return false;
    parsed.parent=o.parent;parsed.prefabAsset=o.prefabAsset;parsed.prefabRoot=o.prefabRoot;
    parsed.prefabSource=o.prefabSource;parsed.prefabIds=o.prefabIds;parsed.prefabOverrides=o.prefabOverrides;
    o=std::move(parsed);return true;
}
namespace {
bool ResolveHierarchy(const Scene& scene,Scene* flattened,std::string& error) {
    // Keep Scene::Find's first match even for duplicate IDs in an in-progress edit.
    // The index lives only for this traversal. Finish all reads before writing an
    // aliased destination, and never publish a partial result on failure.
    struct Node {
        const SceneObject* source;
        enum { Unseen, Visiting, Done } state = Unseen;
        SceneTransform world;
    };
    std::map<SceneObjectId,Node> nodes;
    for(const auto& o:scene.Objects())nodes.emplace(o.id,Node{&o,Node::Unseen,{}});
    std::function<bool(Node&)> visit=[&](Node& node){
        if(node.state==Node::Done)return true;
        if(node.state==Node::Visiting){error="cyclic authored hierarchy";return false;}
        node.state=Node::Visiting;
        const auto& o=*node.source;
        if(o.socket){
            const auto& k=*o.socket;
            auto target=nodes.find(k.target);
            if(target==nodes.end()||!target->second.source->animation||k.joint.empty()||o.body||o.characterMotor||o.ragdoll||o.deformable||o.wheel){error="invalid visual socket owner/target";return false;}
            if(!visit(target->second))return false;
        }
        if(o.parent){
            auto parent=nodes.find(o.parent);
            if(parent==nodes.end()){error="missing parent "+std::to_string(o.parent);return false;}
            if(!visit(parent->second))return false;
            if(flattened)node.world=Compose(parent->second.world,o.transform);
        }else if(flattened)node.world=o.transform;
        node.state=Node::Done;
        return true;
    };
    for(const auto& o:scene.Objects()){
        if(!visit(nodes.at(o.id)))return false;
        for(const auto& pair:o.prefabIds)if(!pair.first||!pair.second||pair.second>=scene.NextId()){
            error="prefab mapped identities must precede scene NextId";return false;
        }
    }
    if(flattened){
        *flattened=scene;
        for(auto& o:flattened->Objects())o.transform=nodes.at(o.id).world;
    }
    return true;
}
}
bool ValidateHierarchy(const Scene& scene,std::string& error) {
    return ResolveHierarchy(scene,nullptr,error);
}
bool FlattenHierarchy(const Scene& scene,Scene& flattened,std::string& error) {
    return ResolveHierarchy(scene,&flattened,error);
}
bool ValidatePrefab(const Scene& prefab,std::string& error) {
    if(!ValidateScenePowertrains(prefab,error))return false;
    if(prefab.Objects().empty()||!ValidateHierarchy(prefab,error)){if(error.empty())error="empty prefab";return false;}
    for(const auto& o:prefab.Objects())if(o.landscape&&o.landscape->planet){error="planetary terrain patches are scene-owned geographic sources, not prefab instances";return false;}
    for(const auto& o:prefab.Objects())if(o.gravitySelection&&o.gravitySelection->mode==GravitySelection::Mode::Field){
        auto* source=prefab.Find(o.gravitySelection->source);if(!source||!source->gravity){error="prefab gravity selection source must be an internal gravity field";return false;}}
    for(const auto& o:prefab.Objects())if(o.wheel){auto* chassis=prefab.Find(o.wheel->chassis);if(!chassis||(o.wheel->part.empty()?!chassis->body:!chassis->deformable)){error="prefab wheel requires an internal chassis body or partition owner";return false;}}
    for(const auto& o:prefab.Objects())if(o.joint){auto a=prefab.Find(o.joint->bodyA),b=prefab.Find(o.joint->bodyB);if(!a||!a->body||(o.joint->bodyB&&(!b||!b->body))){error="prefab joint references missing body";return false;}}
    int roots=0;for(const auto& o:prefab.Objects()){
        roots+=!o.parent;
        if(o.prefabRoot||!o.prefabAsset.empty()){error="nested prefab references are unsupported in M36";return false;}
    }
    if(roots!=1){error="prefab requires exactly one hierarchy root";return false;}
    return true;
}
bool LoadPrefab(const AssetDatabase& assets,const AssetId& asset,Scene& prefab,std::string& error) {
    const auto* r=assets.Find(asset);
    if(!r||r->missing||r->type!=AssetType::Prefab){error="missing or wrong-type prefab asset: "+asset;return false;}
    Scene temp;if(!LoadSceneFromFile(r->path,temp,error)||!ValidatePrefab(temp,error))return false;
    prefab=std::move(temp);return true;
}
bool CreatePrefab(const Scene& scene,SceneObjectId root,Scene& prefab,std::string& error) {
    if(!scene.Find(root)){error="no selected prefab root";return false;}
    if(!ValidateHierarchy(scene,error))return false;
    Scene result;result.Settings().name=scene.Find(root)->name;
    for(const auto& o:scene.Objects()){
        auto id=o.id;while(id&&id!=root){const auto* p=scene.Find(id);if(!p){error="invalid hierarchy";return false;}id=p->parent;}
        if(id!=root)continue;
        auto copy=o;StripLink(copy);
        if(copy.id==root){copy.parent=0;copy.transform=SceneTransform{};}
        result.InsertObject(copy);
    }
    if(!ValidatePrefab(result,error))return false;
    prefab=std::move(result);return true;
}
bool InstantiatePrefab(Scene& scene,const Scene& prefab,const AssetId& asset,const SceneTransform& placement,
                       SceneObjectId& root,std::string& error) {
    if(!IsValidAssetId(asset)||!ValidatePrefab(prefab,error)){if(error.empty())error="invalid prefab asset identity";return false;}
    Scene result=scene;std::map<SceneObjectId,SceneObjectId> ids;
    SceneObjectId sourceRoot=0;
    for(const auto& o:prefab.Objects()){ids[o.id]=result.CreateObject(o.name).id;if(!o.parent)sourceRoot=o.id;}
    root=ids.at(sourceRoot);
    for(const auto& o:prefab.Objects()){
        auto copy=o;for(auto& slot:copy.scripts)slot.properties=ScriptSystem::RemapPropertyEntities(slot.properties,ids);copy.id=ids.at(o.id);copy.parent=o.parent?ids.at(o.parent):0;
        copy.prefabRoot=root;copy.prefabSource=o.id;
        if(copy.render&&copy.render->textureCamera)copy.render->textureCamera=ids.at(copy.render->textureCamera);
        if(copy.deformable)for(auto& a:copy.deformable->attachments)if(a.target){auto it=ids.find(a.target);if(it==ids.end()){error="prefab attachment target outside source";return false;}a.target=it->second;}
        if(copy.gravitySelection&&copy.gravitySelection->source)copy.gravitySelection->source=ids.at(copy.gravitySelection->source);
        if(copy.socket)copy.socket->target=ids.at(copy.socket->target);
        if(copy.wheel)copy.wheel->chassis=ids.at(copy.wheel->chassis);
        if(copy.powertrain)RemapPowertrainReferences(*copy.powertrain,[&](uint64_t id){return ids.at(id);});
        if(copy.joint){copy.joint->bodyA=ids.at(copy.joint->bodyA);if(copy.joint->bodyB)copy.joint->bodyB=ids.at(copy.joint->bodyB);}
        if(o.id==sourceRoot){copy.prefabAsset=asset;copy.prefabIds=ids;copy.transform=placement;}
        *result.Find(copy.id)=copy;
    }
    scene=std::move(result);return true;
}
namespace {
bool ResolveWithSources(const Scene& scene,const AssetDatabase* assets,Scene& resolved,std::string& error,
                        std::map<AssetId,Scene> sources) {
    Scene result=scene;
    for(const auto& root:scene.Objects())if(!root.prefabAsset.empty()){
        if(!assets){error="prefab resolution requires a project asset database";return false;}
        if(root.prefabRoot!=root.id||!root.prefabSource){error="invalid prefab root provenance";return false;}
        if(!sources.count(root.prefabAsset)){Scene source;if(!LoadPrefab(*assets,root.prefabAsset,source,error))return false;sources[root.prefabAsset]=std::move(source);}
        const Scene& source=sources.at(root.prefabAsset);
        const auto* sourceRoot=source.Find(root.prefabSource);
        if(!sourceRoot||sourceRoot->parent){error="prefab source root identity changed";return false;}
        auto mapping=root.prefabIds;std::set<SceneObjectId> destinations;
        for(const auto& pair:mapping)if(!pair.first||!pair.second||!destinations.insert(pair.second).second){error="invalid duplicate prefab identity mapping";return false;}
        for(const auto& o:source.Objects())if(!mapping.count(o.id)){
            auto& placeholder=result.CreateObject(o.name);placeholder.prefabRoot=root.id;
            mapping[o.id]=placeholder.id;
        }
        if(mapping[root.prefabSource]!=root.id){error="prefab root mapping mismatch";return false;}
        for(const auto& old:scene.Objects())if(old.prefabRoot==root.id) {
            if(!mapping.count(old.prefabSource)||mapping.at(old.prefabSource)!=old.id){error="prefab child mapping mismatch";return false;}
            auto& objects=result.Objects();objects.erase(std::remove_if(objects.begin(),objects.end(),[&](const auto& o){return o.id==old.id;}),objects.end());
        }
        for(const auto& o:source.Objects()){
            auto copy=o;
            const auto* old=scene.Find(mapping.at(o.id));
            if(old){copy.prefabOverrides=old->prefabOverrides;if(!ApplyObjectProperties(copy,copy.prefabOverrides,error))return false;}
            for(auto& slot:copy.scripts)slot.properties=ScriptSystem::RemapPropertyEntities(slot.properties,mapping);
            copy.id=mapping.at(o.id);copy.parent=o.parent?mapping.at(o.parent):root.parent;
            copy.prefabRoot=root.id;copy.prefabSource=o.id;
            if(copy.render&&copy.render->textureCamera){auto it=mapping.find(copy.render->textureCamera);if(it==mapping.end()){error="prefab camera reference outside source";return false;}copy.render->textureCamera=it->second;}
            if(copy.deformable)for(auto& a:copy.deformable->attachments)if(a.target){auto it=mapping.find(a.target);if(it==mapping.end()){error="prefab attachment target outside source";return false;}a.target=it->second;}
            if(copy.gravitySelection&&copy.gravitySelection->source){auto target=mapping.find(copy.gravitySelection->source);if(target==mapping.end()){error="gravity source outside prefab";return false;}copy.gravitySelection->source=target->second;}
            if(copy.wheel){auto target=mapping.find(copy.wheel->chassis);if(target==mapping.end()){error="wheel chassis outside prefab";return false;}copy.wheel->chassis=target->second;}
            if(copy.powertrain){for(auto target:PowertrainReferences(*copy.powertrain))if(!mapping.count(target)){error="powertrain reference outside prefab";return false;}RemapPowertrainReferences(*copy.powertrain,[&](uint64_t id){return mapping.at(id);});}
            if(copy.socket){auto target=mapping.find(copy.socket->target);if(target==mapping.end()){error="socket target outside prefab";return false;}copy.socket->target=target->second;}
            if(copy.joint){auto a=mapping.find(copy.joint->bodyA),b=mapping.find(copy.joint->bodyB);if(a==mapping.end()||(copy.joint->bodyB&&b==mapping.end())){error="prefab joint reference outside source";return false;}copy.joint->bodyA=a->second;if(copy.joint->bodyB)copy.joint->bodyB=b->second;}
            if(o.id==root.prefabSource){copy.prefabAsset=root.prefabAsset;copy.prefabIds=mapping;copy.transform=root.transform;}
            // Keep original scene order and gravity precedence. New children append.
            auto* existing=result.Find(copy.id);
            if(existing){if(!existing->prefabRoot){error="prefab mapping collides with unrelated object";return false;}*existing=copy;}
            else result.InsertObject(copy);
        }
    }
    // Restore source-independent scene ordering after resolution.
    // Compute the original first-occurrence ranks once. Newly introduced
    // children retain their existing relative order at the shared final rank;
    // stable_sort still preserves authored gravity/reference precedence.
    std::map<SceneObjectId,std::size_t> sourceRanks;
    for(std::size_t i=0;i<scene.Objects().size();++i)sourceRanks.try_emplace(scene.Objects()[i].id,i);
    const auto rank=[&](SceneObjectId id){const auto found=sourceRanks.find(id);return found==sourceRanks.end()?scene.Objects().size():found->second;};
    std::stable_sort(result.Objects().begin(),result.Objects().end(),[&](const auto& a,const auto& b){
        return rank(a.id)<rank(b.id);
    });
    for(const auto& o:result.Objects())if(o.prefabRoot){const auto* root=result.Find(o.prefabRoot);if(!root||root->prefabAsset.empty()){error="orphaned prefab child";return false;}}
    if(!ValidateHierarchy(result,error))return false;
    resolved=std::move(result);return true;
}
}
bool ResolvePrefabs(const Scene& scene,const AssetDatabase* assets,Scene& resolved,std::string& error) {
    return ResolveWithSources(scene,assets,resolved,error,{});
}
void CapturePrefabEdits(const Scene& before,Scene& after) {
    for(auto& o:after.Objects())if(o.prefabRoot){
        const auto* previous=before.Find(o.id);if(!previous)continue;
        auto normalized=[&](const SceneObject& value){auto copy=value;
            if(copy.render&&copy.render->textureCamera){const auto* root=after.Find(o.prefabRoot);
                if(root)for(const auto& pair:root->prefabIds)if(pair.second==copy.render->textureCamera)copy.render->textureCamera=pair.first;}
            if(copy.joint){const auto* root=after.Find(o.prefabRoot);if(root){const auto a=copy.joint->bodyA,b=copy.joint->bodyB;for(const auto& pair:root->prefabIds){if(pair.second==a)copy.joint->bodyA=pair.first;if(pair.second==b)copy.joint->bodyB=pair.first;}}}
            if(copy.gravitySelection&&copy.gravitySelection->source){const auto* root=after.Find(o.prefabRoot);if(root)for(auto pair:root->prefabIds)if(copy.gravitySelection->source==pair.second){copy.gravitySelection->source=pair.first;break;}}
            if(copy.wheel){const auto* root=after.Find(o.prefabRoot);if(root)for(auto pair:root->prefabIds)if(copy.wheel->chassis==pair.second){copy.wheel->chassis=pair.first;break;}}
            if(copy.powertrain){const auto* root=after.Find(o.prefabRoot);if(root)RemapPowertrainReferences(*copy.powertrain,[&](uint64_t id){for(auto pair:root->prefabIds)if(id==pair.second)return pair.first;return id;});}
            if(copy.socket){const auto* root=after.Find(o.prefabRoot);if(root)for(auto pair:root->prefabIds)if(copy.socket->target==pair.second){copy.socket->target=pair.first;break;}}
            if(copy.deformable){const auto* root=after.Find(o.prefabRoot);if(root)for(auto& a:copy.deformable->attachments)for(auto pair:root->prefabIds)if(a.target==pair.second){a.target=pair.first;break;}}
            std::map<SceneObjectId,SceneObjectId> reverse;const auto* root=after.Find(o.prefabRoot);if(root)for(auto [source,id]:root->prefabIds)reverse[id]=source;for(auto& slot:copy.scripts)slot.properties=ScriptSystem::RemapPropertyEntities(slot.properties,reverse);
            return ObjectProperties(copy);};
        auto a=normalized(*previous),b=normalized(o);
        if(o.prefabRoot==o.id)for(const char* key:{"position","rotation","scale"}){a.erase(key);b.erase(key);}
        for(const auto& pair:b)if(!a.count(pair.first)||a.at(pair.first)!=pair.second)o.prefabOverrides[pair.first]=pair.second;
        for(const auto& pair:a)if(!b.count(pair.first))o.prefabOverrides[pair.first]="@remove";
    }
}
bool RevertPrefabProperty(Scene& scene,SceneObjectId id,const std::string& key,const AssetDatabase& assets,std::string& error) {
    Scene temp=scene;auto* o=temp.Find(id);if(!o||!o->prefabRoot){error="not a prefab instance";return false;}
    o->prefabOverrides.erase(key);
    if(key.find('.')==std::string::npos)for(auto it=o->prefabOverrides.begin();it!=o->prefabOverrides.end();){
        if(it->first.rfind(key+".",0)==0)it=o->prefabOverrides.erase(it);else++it;
    }
    Scene resolved;if(!ResolvePrefabs(temp,&assets,resolved,error))return false;
    scene=std::move(resolved);return true;
}
bool ApplyPrefabSource(Scene& scene,SceneObjectId rootId,const AssetDatabase& assets,std::string& error) {
    const auto* root=scene.Find(rootId);if(!root||root->prefabAsset.empty()){error="select the instance root";return false;}
    const auto* record=assets.Find(root->prefabAsset);
    if(!record||record->missing||record->readOnly||record->type!=AssetType::Prefab){
        error="missing, read-only or wrong-type prefab source";return false;
    }
    Scene source;if(!CreatePrefab(scene,rootId,source,error))return false;
    std::map<SceneObjectId,SceneObjectId> reverse;
    for(const auto& pair:root->prefabIds)reverse[pair.second]=pair.first;
    bool external=false;
    const auto remap=[&](SceneObjectId id){
        const auto found=reverse.find(id);
        if(found!=reverse.end())return found->second;
        external=true;
        return SceneObjectId{};
    };
    for(auto& o:source.Objects()){
        if(!reverse.count(o.id)){error="unmapped instance child";return false;}
        o.id=remap(o.id);if(o.parent)o.parent=remap(o.parent);
        if(o.gravitySelection&&o.gravitySelection->source)o.gravitySelection->source=remap(o.gravitySelection->source);
        if(o.socket)o.socket->target=remap(o.socket->target);
        if(o.wheel)o.wheel->chassis=remap(o.wheel->chassis);
        if(o.powertrain)RemapPowertrainReferences(*o.powertrain,remap);
        if(o.joint){o.joint->bodyA=remap(o.joint->bodyA);if(o.joint->bodyB)o.joint->bodyB=remap(o.joint->bodyB);}
        if(o.deformable)for(auto& attachment:o.deformable->attachments)
            if(attachment.target)attachment.target=remap(attachment.target);
        for(auto& slot:o.scripts)slot.properties=ScriptSystem::RemapPropertyEntities(slot.properties,reverse);
        if(o.render&&o.render->textureCamera)o.render->textureCamera=remap(o.render->textureCamera);
        if(external){error="instance reference outside prefab source";return false;}
    }
    source.SetNextId(1);
    std::string text;
    if(!SaveSceneToString(source,text)){error="cannot serialize prefab source";return false;}
    Scene resolved;
    auto validate=[&](const std::string& candidate,std::string& reason){
        // Resolve every instance (including siblings' overrides) before writing.
        // The editor must also be able to commit the resulting scene as a whole.
        std::map<AssetId,Scene> sources;
        if(!LoadSceneFromString(candidate,sources[root->prefabAsset],reason))return false;
        Scene temp=scene;
        for(auto& o:temp.Objects())if(o.prefabRoot==rootId)o.prefabOverrides.clear();
        if(!ResolveWithSources(temp,&assets,resolved,reason,std::move(sources)))return false;
        std::string sceneText;
        if(!SaveSceneToString(resolved,sceneText)){reason="cannot serialize resolved scene";return false;}
        if(!ValidateAuthoredDocument(sceneText,"scene",reason))return false;
        AssetId id;
        AssetType type;
        std::string provenance;
        const auto meta=record->path+kAssetMetaExtension;
        if(!std::filesystem::is_regular_file(std::filesystem::symlink_status(record->path))||
           !std::filesystem::is_regular_file(std::filesystem::symlink_status(meta))||
           !AssetDatabase::ReadMeta(meta,id,type,provenance,reason)||
           id!=record->id||type!=AssetType::Prefab||provenance!=record->source){
            reason="prefab source missing or registration changed";return false;
        }
        return true;
    };
    if(!WriteAuthoredDocument(record->path,text,"prefab",error,false,true,validate))return false;
    scene=std::move(resolved);return true;
}
