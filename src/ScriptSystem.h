#include <functional>
#include <map>
#include <optional>
#pragma once
#include "Scene.h"
#include "UtilityAI.h"
#include "PhysicsWorld.h"
#include <memory>
#include <string>
#include <vector>
class RuntimeWorld;
class AssetDatabase;
class InputSystem;
struct ScriptAIInspection { SceneObjectId entity=0; std::uint64_t slot=0; std::string name,json; UtilityDecisionStamp stamp{}; };
struct ScriptStateRecord { SceneObjectId entity=0;std::uint64_t slot=0;std::string json="{}"; };
enum class ScriptFieldSource { Automatic, Properties, Instance, State, Hidden };
struct ScriptProperty {
    std::string name, type, text;
    double number = 0;
    bool boolean = false;
    ScriptFieldSource live = ScriptFieldSource::Automatic;
};
struct ScriptMetadataStats {uint64_t parserConstructions=0,referenceInspections=0;};
enum class ScriptInstancePhase { Absent, AwaitingStart, AwaitingRestore, Running, Faulted };
struct ScriptDiagnostic {SceneObjectId entity=0;std::uint64_t slot=0;std::string asset,callback,message;};
// Developer tools, not a project/native-dispatch API. All snapshots own strings;
// no VM handles escape a stopped instruction.
struct ScriptBreakpoint { std::string file; int line=1; bool enabled=true; };
struct ScriptDebugVariable { std::string name,value; std::vector<ScriptDebugVariable> children; };
struct ScriptDebugFrame { std::string file,function,source; bool sourceKnown=false; int line=0,column=0; std::vector<ScriptDebugVariable> variables; };
struct ScriptDebugStop { SceneObjectId entity=0; uint64_t slot=0; std::vector<ScriptDebugFrame> frames; std::string exception = {}; };
enum class ScriptReloadStatus { Pending, Failed, Applied };
enum class ScriptDebugAction { Continue, Into, Over, Out, Cancel };
using ScriptDebugHandler=std::function<ScriptDebugAction(const ScriptDebugStop&)>;
// One main-thread session per world. No backend objects escape this boundary.
class ScriptSystem {
public:
    explicit ScriptSystem(RuntimeWorld* world,const AssetDatabase* assets);
    ~ScriptSystem();
    ScriptSystem(const ScriptSystem&)=delete;
    void Synchronize(const std::vector<SceneObject>& objects);
    void SynchronizeRuntime();
    void InvalidateRuntimeSchedule();
    std::optional<std::vector<SceneObjectId>> DeclaredReferences(SceneObjectId,const SceneScriptSlot&)const;
    // Latest active presentation camera, for project-authored pointing UI.
    void SetView(const glm::mat4& view);
    void ShiftOrigin(glm::dvec3 delta);
    void Start(const InputSystem* input); // lifecycle only; no update or fixed clock
    void Frame(const InputSystem* input,float dt);
    void Fixed(const InputSystem* input,float dt);
    void UIFrame(const InputSystem* input,float dt);
    void Presentation(const InputSystem* input,float dt,float alpha);
    void FractureEvent(SceneObjectId,uint64_t,const std::vector<std::string>&,const std::vector<unsigned>&);
    void AttachmentEvent(SceneObjectId,const std::map<std::string,std::string>&);
    void PhysicsEvent(SceneObjectId self,SceneObjectId other,const PhysicsWorld::TouchEvent& event,bool reverse,SceneObjectId selfBody=0,const std::string& selfJoint="",SceneObjectId otherArticulation=0,const std::string& otherJoint="");
    void UIEvents(const InputSystem* input,float dt);
    void DrainSignals(const InputSystem* input,float dt,bool ui);
    void Stop();
    void RemoveEntities(const std::vector<SceneObjectId>&);
    std::vector<ScriptStateRecord> Capture(bool required=false,const std::vector<SceneObjectId>* only=nullptr) const;
    bool Restore(const std::vector<ScriptStateRecord>& records,std::string& error,bool resume=false);
    const std::vector<ScriptDiagnostic>& Diagnostics() const;
    std::vector<ScriptAIInspection> AIInspections() const;
    // Read-only developer observation; Running means the callback completed,
    // not that project-specific asynchronous resources are ready.
    ScriptInstancePhase InspectPhase(SceneObjectId entity, uint64_t slot) const;
    void SetBudget(unsigned interruptPolls);
    void SetDebugger(ScriptDebugHandler handler, bool breakOnException=false);
    void SetBreakpoints(std::vector<ScriptBreakpoint> points);
    void BreakOnNextInstruction();
    // Invoke only between callbacks, never from a debug handler. Preflight is
    // compile/link only; runtime constructor failures remain isolated diagnostics.
    bool Reload(bool preserveState,std::string& error);
    // Editor Play can poll a compilation while the old image keeps running.
    // A rejected build leaves the live instance and its subscriptions intact.
    ScriptReloadStatus ReloadStep(bool preserveState,std::string& detail,bool wait=false);
    bool ReloadPending() const;
    bool HasReloaded() const;
    bool CheckSources(std::string& error) const;
    const std::vector<std::string>& ConsoleMessages() const;

    static bool ValidateJson(const std::string& text,std::string& error,bool requireObject=true);
    static ScriptMetadataStats MetadataStats();
    static std::vector<SceneObjectId> PropertyEntities(const std::string& values);
    static std::string RemapPropertyEntities(const std::string& values,const std::map<SceneObjectId,SceneObjectId>& ids);
    static bool SetPropertyEntity(std::string& values,const std::string& name,SceneObjectId id);
    static bool ReadProperties(const std::string& schema,const std::string& values,std::vector<ScriptProperty>& out,std::string& error);
    static std::string WriteProperties(const std::vector<ScriptProperty>& values);
    static bool SourceFingerprint(const AssetDatabase& assets,const Scene& scene,std::string& digest,std::string& error,bool strict=true);
    // Compile/link errors only. Full-world projects can also request nonfatal save advice.
    static std::vector<ScriptDiagnostic> CheckProjectSources(const AssetDatabase&,
        std::vector<std::string>* restoreWarnings = nullptr);
    static bool Inspect(const AssetDatabase& assets,const std::string& asset,std::string& schema,std::string& error);
private:
    friend class PlayScriptInspector;
    struct Impl;static Impl& PropertyVM();std::unique_ptr<Impl> m;
};
