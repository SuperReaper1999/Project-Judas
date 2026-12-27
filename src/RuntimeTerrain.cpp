#include "RuntimeTerrain.h"
#include "terrain/TerrainRuntime.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainSamples.h"
#include "terrain/TerrainPersistence.h"
#include "RuntimeWorld.h"
#include "ResourceManager.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include "terrain/TerrainBudget.h"
RuntimeTerrain::RuntimeTerrain(RuntimeWorld& w):world(w){}
RuntimeTerrain::~RuntimeTerrain(){while(!records.empty())Remove(records.begin()->first);}
void RuntimeTerrain::ReleaseGraphics() {
    for (auto& [id, record] : records)
        if (record.landscape) record.landscape->ReleaseGraphics();
}
bool RuntimeTerrain::Has(uint64_t id)const{auto i=records.find(id);return i!=records.end()&&i->second.landscape->State().ready;}
bool RuntimeTerrain::Wait(uint64_t id,std::string& error){auto it=records.find(id);if(it==records.end()||!it->second.landscape){error="missing landscape preparation";return false;}it->second.landscape->Wait();error=it->second.landscape->State().error;return error.empty()&&it->second.landscape->State().ready;}
const RuntimeTerrainStatus* RuntimeTerrain::Status(uint64_t id)const{auto i=records.find(id);return i==records.end()?nullptr:&i->second.landscape->State();}
size_t RuntimeTerrain::LandscapePayloadBytes(uint64_t id)const{auto i=records.find(id);return i==records.end()||!i->second.landscape?0:i->second.landscape->PayloadBytes();}
bool RuntimeTerrain::ReadyToSave()const{for(auto& [id,r]:records)if(r.landscape->State().busy)return false;return true;}
std::vector<uint64_t> RuntimeTerrain::Owners()const{std::vector<uint64_t> out;for(auto& [id,r]:records)out.push_back(id);return out;}
uint64_t RuntimeTerrain::OwnerOf(BodyHandle h)const {
 for(const auto& [id,r]:records)if(r.landscape&&r.landscape->Owns(h))return id;
 return 0;
}
std::string RuntimeTerrain::ContactSurface(BodyHandle body, glm::vec3 point) const {
    for (const auto &[id, record] : records)
        if (record.landscape && record.landscape->Owns(body))
            return record.landscape->ContactSurface(point);
    return {};
}
bool RuntimeTerrain::OwnsGenerated(BodyHandle h)const {return OwnerOf(h)!=0;}
bool RuntimeTerrain::IsLandscape(uint64_t id)const {auto it=records.find(id);return it!=records.end()&&bool(it->second.landscape);}
std::vector<BodyHandle> RuntimeTerrain::Bodies(uint64_t id)const {auto it=records.find(id);return it!=records.end()&&it->second.landscape?it->second.landscape->Bodies():std::vector<BodyHandle>{};}
std::vector<TerrainV2::SolidSnapshot> RuntimeTerrain::Solids(glm::vec3 minimum,glm::vec3 maximum)const{
 std::vector<TerrainV2::SolidSnapshot> result;
 for(const auto& [_,record]:records)if(record.landscape){auto sample=record.landscape->Solid();if(sample.Intersects(minimum,maximum))result.push_back(std::move(sample));}
 return result;
}
void RuntimeTerrain::AppendPlanetAnchors(glm::dvec3 target, std::map<uint64_t,glm::vec3> &roots,
                                         std::vector<std::pair<BodyHandle,glm::vec3>> &bodies) const {
 for(const auto &[_,record]:records)
  if(record.landscape)record.landscape->AppendPlanetAnchors(target,roots,bodies);
}
void RuntimeTerrain::Synchronize(){for(auto& [_,r]:records)if(r.landscape)r.landscape->Synchronize();}
bool RuntimeTerrain::HasLandscapes()const{for(const auto& [_,r]:records)if(r.landscape)return true;return false;}
void RuntimeTerrain::PrepareViews(const std::vector<PlanetView>& views,glm::dvec3 origin,float seconds,float visualBias){for(auto& [_,r]:records)if(r.landscape)r.landscape->PrepareViews(views,origin,seconds,visualBias);}
bool RuntimeTerrain::CreateLandscape(uint64_t id,TerrainV2::Source source,std::string& error){
 if(auto it=records.find(id);it!=records.end()){
  if(!it->second.landscape||it->second.landscape->State().ready||it->second.landscape->State().busy){error="terrain owner already initialized";return false;}
  records.erase(it); // A failed first preparation owns no published support; permit a corrected retry.
 }
 if(records.size()>=TerrainV2::MaxActiveOwners){error="terrain owner budget exceeded";return false;}
 auto runtime=std::make_unique<TerrainV2::Runtime>(world,id);
 if(!runtime->Create(std::move(source),error))return false;
 records[id].landscape=std::move(runtime);return true;
}
bool RuntimeTerrain::CreateAsset(uint64_t id,const std::string& assetId,std::string& error){
 const auto* assets=world.Resources()?world.Resources()->Assets():nullptr;
 const auto* record=assets?assets->Find(assetId):nullptr;
 if(!record||record->missing||record->type!=AssetType::Terrain){error="registered native terrain asset required";return false;}
 TerrainV2::AssetPages pages;TerrainV2::Source source;
 if(!pages.Open(record->path,error)||!TerrainV2::SampleStorage::Open(record->path,8*1024*1024,source,error))return false;
 const auto fingerprint=pages.Index().fingerprint;
 if(!CreateLandscape(id,std::move(source),error))return false;
 records.at(id).landscape->BindAsset(assetId,fingerprint);return true;
}
bool RuntimeTerrain::InstallPrepared(uint64_t id,TerrainV2::PreparedAsset& prepared,std::string& error){
 const auto definition=world.m_scriptDefinitions.find(id);
 if(definition==world.m_scriptDefinitions.end()||!definition->second.landscape||definition->second.landscape->asset!=prepared.asset||records.count(id)){
  error="prepared terrain source does not match its staged owner";return false;
 }
 auto runtime=std::make_unique<TerrainV2::Runtime>(world,id);
 if(!runtime->Install(prepared,error))return false;
 records[id].landscape=std::move(runtime);return true;
}
bool RuntimeTerrain::Brush(uint64_t id,glm::vec3 point,const TerrainV2::Edit& brush,std::string& error){
 const auto i=records.find(id);
 if(i==records.end()){error="terrain not initialized";return false;}
 return i->second.landscape->Brush(point,brush,error);
}
bool RuntimeTerrain::Surface(uint64_t id,glm::vec3 point,const TerrainV2::SurfaceBrush& brush,std::string& error,bool* busy){
 if(busy)*busy=false;
 const auto i=records.find(id);
 if(i==records.end()||!i->second.landscape){error="surface brushes require an initialized V2 landscape";return false;}
 if(brush.connected){
  if(brush.neighbour){error="Use either connected or neighbour for a surface brush";return false;}
  std::vector<TerrainV2::Runtime*> candidates;
  candidates.reserve(records.size());
  for(auto& [_,record]:records)if(record.landscape)candidates.push_back(record.landscape.get());
  bool waiting=false;
  const bool ok=i->second.landscape->ConnectedSurface(point,brush,candidates,error,waiting);
  if(busy)*busy=waiting;
  return ok;
 }
 TerrainV2::Runtime* other=nullptr;
 if(brush.neighbour){
  const auto j=records.find(brush.neighbour);
  if(j==records.end() || !j->second.landscape || i==j){error="choose a different initialized landscape neighbour";return false;}
  other=j->second.landscape.get();
 }
 return i->second.landscape->Surface(point,brush,error,other);
}
void RuntimeTerrain::Advance(){for(auto& [_,r]:records)r.landscape->Advance();}
void RuntimeTerrain::Remove(uint64_t id){records.erase(id);}
void RuntimeTerrain::Draw(Renderer& renderer)const{for(auto& [_,r]:records)r.landscape->Draw(renderer);}
void RuntimeTerrain::AppendShadowCasters(std::vector<JudasLighting::ShadowCaster>& casters)const{
 for(const auto& [_,record]:records)record.landscape->AppendShadowCasters(casters);
}
bool RuntimeTerrain::Capture(uint64_t id,std::string& out,std::string& error)const{
 out.clear();const auto i=records.find(id);
 return i==records.end()||i->second.landscape->Capture(out,error);
}
bool RuntimeTerrain::Restore(uint64_t id,const std::string& bytes,std::string& error,bool asynchronous){
 if(bytes.size()>TerrainV2::MaximumSnapshotBytes){error="terrain snapshot exceeds the 8 MiB continuation budget";return false;}
 if(bytes.empty())return true;
 if(const auto i=records.find(id);i!=records.end())return i->second.landscape->Restore(bytes,error,asynchronous);
 auto runtime=std::make_unique<TerrainV2::Runtime>(world,id);
 if(!runtime->Restore(bytes,error,asynchronous))return false;
 records[id].landscape=std::move(runtime);return true;
}

bool RuntimeTerrain::SetRoad(uint64_t id,const std::vector<glm::vec3>& points,float width,std::string& error,
                             const TerrainV2::RoadGrade* grade,const std::vector<float>& banks,TerrainV2::RoadLayout layout){
    auto lookup=[&](uint64_t tile)->TerrainV2::Runtime*{
        auto it=records.find(tile);
        return it==records.end()?nullptr:it->second.landscape.get();
    };
    auto apply=[&](TerrainV2::Runtime& road){
        if(!grade)return road.SetRoad(points,width,error,banks,layout);
        auto* bed=lookup(grade->landscape);
        auto* peer=lookup(grade->neighbour);
        if(!bed || (grade->neighbour && !peer) || bed==peer || bed==&road || peer==&road){
            error="Choose distinct live landscape owners for grading";
            return false;
        }
        return road.SetRoad(points,width,error,banks,layout,bed,peer,grade->shoulder,grade->clearance);
    };
    if(auto it=records.find(id);it!=records.end())
        return apply(*it->second.landscape);
    if(records.size()>=TerrainV2::MaxActiveOwners){error="terrain owner budget exceeded";return false;}
    // Allocate the record before a fresh road can commit a landscape grade.
    decltype(records) pending;
    pending.emplace(id,Record{std::make_unique<TerrainV2::Runtime>(world,id)});
    if(!apply(*pending.begin()->second.landscape))return false;
    records.insert(pending.extract(pending.begin()));
    return true;
}
