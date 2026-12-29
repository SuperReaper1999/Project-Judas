#pragma once
#include "SaveStorage.h"
#include "JobSystem.h"
#include <memory>
#include <set>
class SceneSession;class RuntimeWorld;class ResourceManager;class InteractivePlay;
class Project;class AssetDatabase;
// Canonical active package requirements shared by capture and offline preflight.
std::string ModSaveContext(const Project&);
// Existing content identity, normalized for packaging-only settings. A package's
// exclusion report retains hashes, never loadable assets or simulation state.
bool ComputeSaveContentFingerprint(const Project&,const AssetDatabase&,
 const std::vector<std::string>& scenes,std::string& digest,std::string& error,
 const JobContext* cancel=nullptr);
struct SaveRequestStatus {
 uint64_t id=0;
 std::string operation,slot,state="queued",error;
 bool recovered=false,migrated=false;
 std::string migrationReport;
 // Populated only on a successful progress read. Never installs a replacement world.
 std::string progress;
 unsigned progressVersion=0;
 double migrationMs=0,captureMs=0,workerMs=0,restoreMs=0;
 size_t bytes=0;
 // Owner-boundary observations. Times may overlap and are not additive.
 std::string waitingFor;
 double queuedMs=0,identityMs=0,workerQueueMs=0,elapsedMs=0;
 std::chrono::steady_clock::time_point requestedAt;
};
// Project/session owner-thread service. Worker products contain immutable data;
// they never retain world, VM, scene-session or native-resource pointers.
class SaveService {
public:
 enum class Scope { Desktop, Dedicated };
 SaveService(SceneSession&,ResourceManager&,bool editor=false,Scope scope=Scope::Desktop);~SaveService();
 uint64_t Request(const std::string& operation,const std::string& slot,const std::string& name,const std::string& metadata,std::string& error,bool migrate=false,const std::string& progress={});
 bool Cancel(uint64_t);
 const SaveRequestStatus* Status(uint64_t)const;
 const std::vector<SaveSlotInfo>& List()const{return m_slots;}
 bool Busy()const{return m_active!=0;}
 void Advance(std::unique_ptr<RuntimeWorld>&,InteractivePlay&,std::string&);
 // Verification is selected when a queued snapshot is submitted to the worker.
 void AdvanceDedicated(std::unique_ptr<RuntimeWorld>&,std::string&,bool verifyWrite=false);
 const std::string& Root()const{return m_root;}
 const std::string& Identity()const{return m_identity;}
 const std::string& Content()const{return m_content;}
private:
 void AdvanceImpl(std::unique_ptr<RuntimeWorld>&,InteractivePlay*,std::string&,bool verifyWrite=false);
 const bool m_dedicated;
 struct Product;SceneSession& m_session;ResourceManager& m_resources;
 std::string m_mode,m_progress;
 unsigned m_progressVersion=1;
 std::string m_root,m_identity,m_content,m_identityError,m_name,m_metadata;std::set<std::string> m_protectedSlots;bool m_allowMigration=false;
 std::map<uint64_t,SaveRequestStatus> m_requests;std::vector<SaveSlotInfo> m_slots;
 uint64_t m_active=0;JobHandle m_job,m_identityJob;std::shared_ptr<Product> m_product,m_identityProduct;
 std::unique_ptr<RuntimeWorld> m_staged;std::shared_ptr<SceneSession> m_stagedSession;
 std::chrono::steady_clock::time_point m_restoreStart;
 void Finish(const std::string&);
 void RefreshContent();
};
