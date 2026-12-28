#include <sstream>
#include "EditorPanels.h"
#include "EditorBakeJob.h"
#include "EditorContext.h"
#include "EditorDocument.h"
#include "NavigationAsset.h"
#include "NavigationSystem.h"
#include "Prefab.h"
#include "Project.h"
#include "SceneFingerprint.h"
#include "SceneSerialization.h"
#include <filesystem>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {
constexpr size_t inputLimit=2u<<20, outputLimit=8u<<20;

bool Read(int fd, size_t limit, std::string &bytes) {
    auto size=lseek(fd,0,SEEK_END);
    if (size<=0 || size_t(size)>limit) return false;
    bytes.resize(size);
    return pread(fd,bytes.data(),size,0)==size;
}

std::string Snapshot(EditorContext &c, uint64_t owner, unsigned kind, std::string &input,
                     std::string &identity, std::string &assets) {
    namespace fs=std::filesystem;
    auto &scene=c.document.GetScene();
    auto *o=scene.Find(owner);
    if (!o || !o->navigationSurface || !o->navigationSurface->enabled || o->landscape)
        return "Select an enabled static navigation surface.";
    if (c.terrainPending || c.project.ModSession() || !c.assets.ModCatalog().empty() ||
        !c.assets.Problems().empty() || c.document.ExternalChanged())
        return "Finish pending edits and reload changed inputs first.";
    if (scene.Objects().size()>256) return "Navigation jobs support up to 256 objects.";
    for (const auto &part:scene.Objects()) {
        if (part.landscape || part.planet || part.prefabRoot || !part.prefabAsset.empty() ||
            (part.body && part.body->shape!=SceneShape::Box && part.body->shape!=SceneShape::Compound &&
             part.body->shape!=SceneShape::Sphere))
            return "Use primitive colliders without prefabs, planets or landscapes for this job.";
    }
    auto &n=*o->navigationSurface;
    const auto &profiles=c.project.Settings().navigation.profiles;
    std::string error;
    if (!profiles.count(n.profile) || !ValidateNavigationBakeSettings(n,profiles.at(n.profile),error) ||
        4.*n.halfExtents.x*n.halfExtents.z/(double(n.cellSize)*n.cellSize)>1048576)
        return "Check navigation profile and surface bounds (up to 1,048,576 cells). "+error;
    std::error_code ec;
    auto root=fs::canonical(c.project.RootDir(),ec);
    if (ec) return "Project unavailable.";
    auto folder=fs::canonical(c.project.AssetsDir(),ec);
    auto rel=folder.lexically_relative(root);
    if (ec || rel.empty() || rel=="." || *rel.begin()==".." ||
        fs::canonical(c.assets.AssetsDir(),ec)!=folder || ec) return "Check project asset directory.";
    assets=folder.string();
    std::string text, disk;
    if (!SaveSceneToString(scene,text) || !SceneFingerprintSha256File(c.project.ProjectFile(),disk,error))
        return "Cannot snapshot scene and project.";
    auto settings=Project::SerializeToString(c.project.Settings());
    input=std::to_string(kind)+" "+std::to_string(owner)+" "+std::to_string(settings.size())+"\n"+settings+text;
    if (input.size()>inputLimit) return "Navigation job exceeds 2 MiB.";
    identity=SceneFingerprintSha256(input)+disk+assets;
    return {};
}
}

EditorBakeJob::~EditorBakeJob() {
    process.Reset();
    if (fd>=0) close(fd);
}

std::string EditorBakeJob::Start(EditorContext &c, unsigned requested) {
    if (requested!=JUDAS_CHECK_NAVIGATION && requested!=JUDAS_BAKE_NAVIGATION) return "Unknown task.";
    kind=requested;
    owner=c.document.Selected();
    std::string input;
    auto error=Snapshot(c,owner,kind,input,identity,assets);
    if (!error.empty()) return error;
    int raw=memfd_create("judas-navigation",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    if (raw<0) return "Cannot allocate navigation snapshot.";
    fd=fcntl(raw,F_DUPFD_CLOEXEC,10);
    close(raw);
    if (fd<0 || write(fd,input.data(),input.size())!=ssize_t(input.size()))
        return "Cannot stage navigation snapshot.";
    process.StartNavigation(fd);
    return process.Error();
}

int RunEditorBakeWorker() {
    // The supervisor supplies a private anonymous descriptor, never a project path.
    if (fcntl(3,F_GET_SEALS)!=0) return 2;
    auto packet=[](std::string_view s){return send(1,s.data(),s.size(),MSG_NOSIGNAL)==ssize_t(s.size());};
    std::string bytes,error;
    if (!packet("v1 1 1 3 0 progress") || !Read(3,inputLimit,bytes)) return 2;
    auto pos=bytes.find('\n');
    unsigned kind;
    uint64_t id;
    size_t length;
    if (pos>64 || !(std::istringstream(bytes.substr(0,pos))>>kind>>id>>length) ||
        length>=bytes.size()-pos-1) return 2;
    ProjectSettings settings;
    Scene scene,flat;
    if (!Project::ParseFromString(bytes.substr(pos+1,length),settings,error) ||
        !LoadSceneFromString(bytes.substr(pos+1+length),scene,error) || !FlattenHierarchy(scene,flat,error))
        return 2;
    auto *o=flat.Find(id);
    NavigationGeometry geometry;
    if (!o || !o->navigationSurface ||
        !CollectNavigationGeometry(flat,*o,settings.navigation,geometry,error,nullptr) ||
        geometry.triangles.empty()) return 2;
    if (!packet("v1 2 2 3 0 progress")) return 2;
    if (kind==JUDAS_BAKE_NAVIGATION) {
        NavigationData data;
        auto &surface=*o->navigationSurface;
        if (!BakeNavigationGeometry(geometry,surface,settings.navigation.profiles.at(surface.profile),data,error) ||
            data.layers.empty() || !NavigationSystem::PrepareSurface(std::make_shared<NavigationData>(data),error) ||
            !SaveNavigation("/proc/self/fd/3",data,error)) return 2;
    } else if (kind!=JUDAS_CHECK_NAVIGATION) return 2;
    return packet("v1 3 3 3 0 done") ? 0 : 2;
}

std::string EditorBakeJob::Poll(bool &finished) {
    process.Poll();
    if (process.State()==JUDAS_JOB_FAILED) return process.Error()+" Check walkable geometry and bounds.";
    finished=process.State()==JUDAS_JOB_DONE;
    if (!finished || kind==JUDAS_CHECK_NAVIGATION) return {};
    std::string error;
    NavigationData data;
    if (!Read(fd,outputLimit,result) ||
        !DecodeNavigation({result.begin(),result.end()},data,error) || data.layers.empty())
        return "Invalid navigation result. "+error;
    layers=data.layers.size();
    return {};
}

std::string EditorBakeJob::Apply(EditorContext &c, std::string &asset) {
    std::string input,now,folder;
    auto error=Snapshot(c,owner,kind,input,now,folder);
    if (!error.empty()) return error;
    if (now!=identity || !layers || owner!=c.document.Selected()) return "Inputs changed. Bake again.";
    const auto id=MintAssetId();
    if (c.assets.Find(id) || !PublishEditorNavigation(c.project,folder,id,result,error))
        return "Cannot publish fresh navigation asset. "+error;
    c.assets.Scan(c.project.RootDir(),c.project.AssetsDir());
    auto *record=c.assets.Find(id);
    if (!record || record->missing || record->type!=AssetType::Navigation) return "Navigation registration failed.";
    auto &doc=c.document;
    doc.BeginEdit();
    doc.GetScene().Find(owner)->navigationSurface->asset=id;
    doc.CommitEdit(false);
    if (!doc.ValidationError().empty()) return doc.ValidationError();
    asset=id;
    return {};
}
