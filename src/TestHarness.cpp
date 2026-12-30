#include "PerformanceProfiler.h"
#include "TestHarness.h"
#include "PhysicsEventDebugger.h"
#include "InteractivePlay.h"
#include "RuntimeWorld.h"
#include "NetworkSession.h"
#include "DynamicBody.h"
#include "ScriptSystem.h"
#include "SceneSession.h"
#include "SaveService.h"
#include "Renderer.h"
#include "Window.h"
#include "ScreenshotWriter.h"
#include "SimulationTiming.h"
#include <SDL2/SDL.h>
#include <cmath>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <cstdio>
#include <map>
#include <limits>
#include <stdexcept>
#include <vector>
#include <utility>
namespace {
struct Command {std::string kind,name,path;int begin=0,end=0,width=0,height=0;float value=0,other=0,pressure=0;std::int64_t finger=0;int down=0;std::uint64_t entity=0,slot=0;};
struct Script {int frames=600,logEvery=1;float seconds=SimulationTiming::kFixedTimestep;bool realtime=false,presentAll=false;std::string entity,debugReport;bool debug=false;std::vector<std::string> debugActions;std::vector<Command> commands;};
void Require(bool ok,const std::string& error){if(!ok)throw std::runtime_error(error);}
struct TestHaptics {
 InputSystem& input;
 RumbleBackend previous;
 bool gamepad=false,phone=false;
 explicit TestHaptics(InputSystem& in):input(in),previous(std::move(in.rumbleBackend)){
  input.rumbleBackend=[this](RumbleOperation operation,RumbleDevice device,const std::string& token,
      float low,float high,unsigned ms){
   if(operation==RumbleOperation::Stop){
    std::puts("[TestHarness] RUMBLE stop");return true;
   }
   const bool pad=gamepad&&device!=RumbleDevice::Phone&&(token.empty()||token=="test-pad");
   const bool handset=phone&&device!=RumbleDevice::Gamepad;
   if(!pad&&!handset)return false;
   if(operation==RumbleOperation::Play)
    std::printf("[TestHarness] RUMBLE %s %.6f %.6f %u %s\n",
        pad?"gamepad":"phone",low,high,ms,token.empty()?"default":token.c_str());
   return true;
  };
 }
 ~TestHaptics(){input.StopRumble();input.rumbleBackend=std::move(previous);}
};
Script Load(const std::string& path,const InputMap& map){
 std::ifstream f(path);Require(bool(f),"cannot open "+path);Script s;std::string line;unsigned index=0;
 while(std::getline(f,line)){++index;line=line.substr(0,line.find('#'));std::istringstream in(line);std::string op;in>>op;if(op.empty())continue;Command c;c.kind=op;
  if(op=="STEPS"||op=="FRAMES")in>>s.frames;
  else if(op=="PHYSICS_DEBUG"){in>>s.debugReport;s.debug=true;}
  else if(op=="DEBUG_ACTION"){in>>c.name;s.debug=true;s.debugActions.push_back(c.name);}
  else if(op=="DEBUG_EXPECT")in>>c.name>>c.value;
  else if(op=="LOG_EVERY")in>>s.logEvery;
  else if(op=="REALTIME"){in>>s.frames;s.realtime=true;}
  else if(op=="PRESENT_ALL")s.presentAll=true;
  else if(op=="FRAME_SECONDS")in>>s.seconds;
  else if(op=="ENTITY")in>>s.entity;
  else if(op=="RESIZE"||op=="EXPECT_VIEWPORT")in>>c.width>>c.height>>c.begin;
  else if(op=="HAPTICS")in>>c.name>>c.begin;
  else if(op=="SAVE_SLOT"||op=="LOAD_SLOT"){in>>c.name>>c.begin;Require(c.name.rfind("test-",0)==0,"expected test- slot");}
  else if(op=="RELOAD_SCENE")in>>c.begin;
  else if(op=="SCREENSHOT")in>>c.begin>>c.path;
  else if(op=="HOLD"){in>>c.name>>c.begin>>c.end;c.value=1;c.name="key:"+c.name;}
  else if(op=="TAP"){in>>c.name>>c.begin;c.end=c.begin+1;c.value=1;c.name="key:"+(c.name=="SPACE"?std::string("Space"):c.name);}
  else if(op=="ACTION"||op=="AXIS"){in>>c.name>>c.value>>c.begin>>c.end;auto* entry=map.Find(c.name);Require(entry&&!entry->bindings.empty(),"unknown/unbound input "+c.name);Require(entry->axis==(op=="AXIS"),"input kind mismatch "+c.name);auto b=entry->bindings.front();Require(b.scale!=0,"zero binding scale");if(op=="AXIS"&&b.deadzone>0){const float v=c.value/b.scale;c.value=v==0?0:std::copysign(b.deadzone+std::abs(v)*(1-b.deadzone),v);}else c.value/=b.scale;c.name=b.control;}
  else if(op=="CONTROL")in>>c.name>>c.value>>c.begin>>c.end;
  else if(op=="LOOK")in>>c.value>>c.other>>c.begin;
  else if(op=="TILT")in>>c.value>>c.other>>c.pressure>>c.width>>c.begin;
  else if(op=="TILT_CLEAR")in>>c.begin;
  else if(op=="POINTER"||op=="POINTER_DOWN"||op=="POINTER_UP")in>>c.value>>c.other>>c.begin;
  else if(op=="TOUCH_DOWN"||op=="TOUCH_MOVE")in>>c.finger>>c.value>>c.other>>c.pressure>>c.begin;
  else if(op=="TOUCH_UP")in>>c.finger>>c.value>>c.other>>c.begin;
  else if(op=="EXPECT_POINTER")in>>c.value>>c.other>>c.down>>c.begin;
  else if(op=="EXPECT_TOUCHES")in>>c.value>>c.begin;
  else if(op=="SAMPLE_GRAVITY"){glm::vec3 p;in>>p.x>>p.y>>p.z;c.path=std::to_string(p.x)+" "+std::to_string(p.y)+" "+std::to_string(p.z);}
  else if(op=="EXPECT_AXIS"||op=="EXPECT_HELD"){
   in>>c.name>>c.value>>c.begin;auto* entry=map.Find(c.name);
   Require(entry&&!entry->bindings.empty(),"unknown/unbound expectation input "+c.name);
   Require(entry->axis==(op=="EXPECT_AXIS"),"expectation input kind mismatch "+c.name);
  }
  else if(op=="EXPECT_QUIT"||op=="EXPECT_NO_QUIT")in>>c.begin;
  else if(op=="EXPECT_SCRIPT_FAULT")in>>c.begin>>c.end>>c.entity>>c.slot>>c.path>>std::quoted(c.name);
  else if(op=="EXPECT_BOUNDARY_ERROR")in>>c.begin>>std::quoted(c.name);
  else if(op=="EXPECT_SCENE")in>>c.name>>c.begin;
  else if(op=="WAIT_SERVICES")in>>c.name>>c.value>>c.begin;
  else if(op=="WAIT_REPLICA"){
   // Compare the compact state bytes the session published. The wait is
   // read-only and shares the normal timeout, profiling and zero-clock path.
   c.kind="WAIT_SERVICES";c.name="network";
   in>>c.entity>>std::quoted(c.path)>>c.value>>c.begin;
   Require(c.entity&&!c.path.empty()&&c.path.size()<=1024,"WAIT_REPLICA requires an entity and a compact state");
  }
  else if(op=="EXPECT_PAUSED")in>>c.value>>c.begin;
  else throw std::runtime_error("unknown directive "+op);
  Require(!in.fail(),"invalid arguments at line "+std::to_string(index));std::string extra;Require(!(in>>extra),"extra argument at line "+std::to_string(index));
  if(op=="DEBUG_EXPECT")Require(std::isfinite(c.value)&&c.value>=0&&c.value<=1000000000.f&&std::floor(c.value)==c.value,"DEBUG_EXPECT requires a nonnegative integral count up to one billion");
  if(op=="EXPECT_HELD"||op=="EXPECT_PAUSED")Require(c.value==0||c.value==1,"boolean expectation must be 0 or 1");
  if(op=="HAPTICS")Require(c.name=="off"||c.name=="gamepad"||c.name=="phone"||c.name=="both","invalid synthetic haptics mode");
  if(op=="SCREENSHOT")Require(!c.path.empty(),"empty screenshot path");
  s.commands.push_back(c);
 }
 Require(s.frames>0&&s.frames<=1000000&&s.logEvery>=0&&std::isfinite(s.seconds)&&s.seconds>=0&&s.seconds<=.25f,"invalid frame count/clock");
 for(const auto& c:s.commands)if(c.kind=="SAVE_SLOT"||c.kind=="LOAD_SLOT"||c.kind=="RELOAD_SCENE"||c.kind=="RESIZE"||c.kind=="HAPTICS"||c.kind=="SCREENSHOT"||c.kind=="LOOK"||(c.kind.rfind("POINTER",0)==0)||(c.kind.rfind("TOUCH_",0)==0)||c.kind.rfind("EXPECT_",0)==0||c.kind=="WAIT_SERVICES")Require(c.begin>=0&&c.begin<s.frames&&std::isfinite(c.value)&&std::isfinite(c.other),"invalid command frame/value");
 for(const auto& c:s.commands)if(c.kind=="ACTION"||c.kind=="AXIS"||c.kind=="HOLD"||c.kind=="TAP"||c.kind=="CONTROL")Require(c.begin>=0&&c.end>c.begin&&c.end<=s.frames&&std::isfinite(c.value),"invalid input interval");
 for(const auto& c:s.commands){
  if(c.kind=="EXPECT_SCRIPT_FAULT")Require(c.end>c.begin&&c.end<=s.frames&&c.entity&&c.slot&&!c.path.empty()&&!c.name.empty(),"invalid script fault expectation");
  if(c.kind=="RESIZE"||c.kind=="EXPECT_VIEWPORT")Require(c.width>=1&&c.height>=1&&c.width<=8192&&c.height<=8192,"window dimensions must be 1..8192");
  if(c.kind.rfind("POINTER",0)==0)Require(double(c.value)>=std::numeric_limits<int>::min()&&double(c.value)<=std::numeric_limits<int>::max()&&double(c.other)>=std::numeric_limits<int>::min()&&double(c.other)<=std::numeric_limits<int>::max(),"pointer pixels exceed integer range");
  if(c.kind=="EXPECT_POINTER")Require((c.down==0||c.down==1)&&c.value>=0&&c.value<=1&&c.other>=0&&c.other<=1,"invalid pointer expectation");
  if(c.kind=="EXPECT_TOUCHES")Require(c.value>=0&&c.value<=10&&std::floor(c.value)==c.value,"invalid touch count expectation");
  if(c.kind=="TILT"||c.kind=="TILT_CLEAR")Require(c.begin>=0&&c.begin<s.frames&&
     std::isfinite(c.value)&&std::isfinite(c.other)&&std::isfinite(c.pressure)&&c.width>=0&&c.width<=3,"invalid tilt frame, sample or quarter turns");
  if(c.kind.rfind("TOUCH_",0)==0)Require(c.finger>=0&&c.value>=0&&c.value<=1&&c.other>=0&&c.other<=1&&std::isfinite(c.pressure)&&c.pressure>=0&&c.pressure<=1,"invalid normalized touch contact");
 }
 return s;
}
}
int RunTestHarness(Window& window,Renderer& renderer,InteractivePlay& play,const std::string& path,const std::function<void()>& beforeFrame,const std::function<void()>& afterFrame,const std::function<bool(const std::string&)>& servicesReady,const std::function<void(bool)>& debugSave){
 try{
  const auto script=Load(path,window.Input().Map());window.SetTestInputMode(true);GraphicsSetSwapInterval(0);
  std::shared_ptr<PhysicsEventDebugger> physicsDebug;
  struct DebugSessionGuard {
   InteractivePlay& play;std::shared_ptr<PhysicsEventDebugger> previous;
   ~DebugSessionGuard(){if(auto current=play.PhysicsDebugger();current&&current!=previous)current->SetHandler({});play.SetPhysicsDebugger(previous);}
  } debugSession{play,play.PhysicsDebugger()};
  std::size_t debugAction=0;
  if(script.debug){
   physicsDebug=std::make_shared<PhysicsEventDebugger>(script.debugReport);PerformanceProfiler::Get().Enable(true);
   physicsDebug->SetHandler([&](const auto& snapshot){
    using Action=PhysicsEventDebugger::Command;
    std::printf("[PhysicsDebug] %s fixed=%zu event=%llu group=%llu t=%.9g flight=%d\n",PhysicsEventDebugger::PhaseName(snapshot.boundary.phase),snapshot.fixedSteps,(unsigned long long)snapshot.boundary.event,(unsigned long long)snapshot.boundary.timeGroup,snapshot.boundary.macroTime,int(snapshot.inFlight));
    if(!snapshot.inFlight&&servicesReady&&!servicesReady("save"))return Action::Hold;
    if(debugAction==script.debugActions.size())return snapshot.inFlight?Action::Fixed:Action::Hold;
    const auto& name=script.debugActions[debugAction++];
    for(const auto& item:std::vector<std::pair<std::string,Action>>{{"fixed",Action::Fixed},{"event",Action::Event},{"phase",Action::Phase},{"arm",Action::Arm},{"live",Action::Realtime},{"pause",Action::Pause},{"checkpoint",Action::Checkpoint},{"restore",Action::Restore},{"detach",Action::Detach}})if(item.first==name)return item.second;
    throw std::runtime_error("unknown DEBUG_ACTION: "+name);
   });
   play.SetPhysicsDebugger(physicsDebug);
  }
  std::unique_ptr<TestHaptics> haptics;
  for(const auto& command:script.commands)if(command.kind=="HAPTICS"){
   haptics=std::make_unique<TestHaptics>(window.Input());break;
  }
  for(const auto& c:script.commands)if(c.kind=="SAMPLE_GRAVITY"){glm::vec3 p;std::istringstream(c.path)>>p.x>>p.y>>p.z;auto g=play.World().Gravity().Sample(p);std::printf("sample,%.8f,%.8f,%.8f,%.8f,%.8f,%.8f\n",p.x,p.y,p.z,g.x,g.y,g.z);}
  Uint64 last=SDL_GetPerformanceCounter();
  std::printf("step,time,posX,posY,posZ,upX,upY,upZ,grounded,velX,velY,velZ,gravX,gravY,gravZ,controlled,frame,steps,paused");
  for(size_t i=0;i<play.World().DynamicBodies().size();++i){std::printf(",obj%zuPosX,obj%zuPosY,obj%zuPosZ,obj%zuVelX,obj%zuVelY,obj%zuVelZ",i,i,i,i,i,i);}
  std::printf("\n");
  const auto quit=[&](int frame){
   if(!play.QuitRequested())return false;
   // A successful early quit must not silently discard later required proof.
   for(const auto& c:script.commands)if(c.begin>frame&&c.kind!="EXPECT_QUIT"&&
      (c.kind.rfind("EXPECT_",0)==0||c.kind=="SCREENSHOT"||c.kind=="WAIT_SERVICES"))
       throw std::runtime_error("quit requested before pending "+c.kind+" at frame "+std::to_string(c.begin));
   std::printf("[TestHarness] quit requested at frame %d\n",frame);return true;
  };
  Uint64 previousSwap=0;
  for(int frame=0;frame<script.frames;++frame){
   const auto begin=script.presentAll?SDL_GetPerformanceCounter():0;
   if(script.presentAll)renderer.ResetStats();
   ProfileFrame frameProfile("scripted application frame");
   if(beforeFrame)beforeFrame();
   for(const auto& c:script.commands)if(c.kind=="RESIZE"&&frame==c.begin){std::string error;Require(window.Resize(c.width,c.height,error),error);}
   // No PollEvents: real desktop devices cannot contaminate deterministic input.
   window.BeginTestFrame();
   for(const auto& c:script.commands){
    if(c.kind=="HAPTICS"&&frame==c.begin){
     window.Input().StopRumble();
     haptics->gamepad=c.name=="gamepad"||c.name=="both";
     haptics->phone=c.name=="phone"||c.name=="both";
    }
    if(c.kind=="HOLD"||c.kind=="TAP"||c.kind=="ACTION"||c.kind=="AXIS"||c.kind=="CONTROL"){
     if(frame==c.begin)window.ApplyTestPhysical(c.name,c.value);
     if(frame==c.end)window.ApplyTestPhysical(c.name,0);
    }
    if(frame==c.begin&&c.kind=="LOOK"){window.Input().AddDelta("mouse:dx",c.value);window.Input().AddDelta("mouse:dy",c.other);window.QueueTestMouseDelta(int(c.value),int(c.other));}
    if(frame==c.begin&&c.kind=="TILT")window.SetTestTilt(InputTilt{c.value,c.other,c.pressure},static_cast<unsigned>(c.width));
    if(frame==c.begin&&c.kind=="TILT_CLEAR")window.SetTestTilt(std::nullopt);
    if(frame==c.begin&&c.kind.rfind("POINTER",0)==0){window.SetTestPointer(int(c.value),int(c.other));if(c.kind!="POINTER")window.ApplyTestPhysical("mouse:Left",c.kind=="POINTER_DOWN"?1.f:0.f);}
    if(frame==c.begin&&c.kind.rfind("TOUCH_",0)==0){const bool active=window.Input().TouchId(0,c.finger)!=0;Require(c.kind=="TOUCH_DOWN"?!active:active,"touch transition requires matching contact lifetime");window.SetTestTouch(c.finger,c.value,c.other,c.pressure,c.kind!="TOUCH_UP");}
    if(frame==c.begin&&c.kind=="TAP"){if(c.name=="key:Space")window.RequestTestJump();if(c.name=="key:R")window.RequestTestReset();if(c.name=="key:F")window.RequestTestControlToggle();}
    if(c.kind=="HOLD")window.Input().SetPhysical(c.name,frame>=c.begin&&frame<c.end?1:0);
   }
   bool capture=false;for(const auto& c:script.commands)capture|=c.kind=="SCREENSHOT"&&c.begin==frame;
   float dt=script.seconds;if(script.realtime){auto now=SDL_GetPerformanceCounter();dt=float(now-last)/SDL_GetPerformanceFrequency();last=now;}
   play.Frame(window,renderer,dt,capture||script.realtime||script.presentAll);
   if(play.ConsumeDiagnosticClockReset())last=SDL_GetPerformanceCounter();
   if(physicsDebug){const bool checkpoint=physicsDebug->ConsumeCheckpoint(),restore=physicsDebug->ConsumeRestore();if(checkpoint||restore){Require(bool(debugSave),"debug checkpoint needs the normal project save service");debugSave(restore);}}
   const Command* expectedFault=nullptr;
   for(const auto& c:script.commands)if(c.kind=="EXPECT_SCRIPT_FAULT"&&frame>=c.begin&&frame<c.end){
    Require(!expectedFault,"overlapping script fault expectations");
    expectedFault=&c;
   }
   auto* scripts=play.World().Scripts();
   if(expectedFault){
    Require(scripts&&scripts->Diagnostics().size()==1,"expected one script fault at frame "+std::to_string(frame));
    const auto& fault=scripts->Diagnostics().front();
    Require(fault.entity==expectedFault->entity&&fault.slot==expectedFault->slot&&fault.callback==expectedFault->path&&
            fault.message.find(expectedFault->name)!=std::string::npos&&
            scripts->InspectPhase(fault.entity,fault.slot)==ScriptInstancePhase::Faulted,
            "unexpected script fault at frame "+std::to_string(frame)+": "+fault.message);
   }else if(scripts&&!scripts->Diagnostics().empty())throw std::runtime_error("script callback failed: "+scripts->Diagnostics().front().message);
   for(const auto& c:script.commands)if(c.begin==frame){
    if(c.kind=="SAVE_SLOT"||c.kind=="LOAD_SLOT"||c.kind=="RELOAD_SCENE"){
     auto session=play.World().SceneControl();
     Require(session && play.World().Resources(),"project session required");
     std::string error;
     if(c.kind=="RELOAD_SCENE"){
      const bool accepted=session->Reload(error);
      Require(accepted,"scene reload rejected: "+error);
     }else{
      auto* saves=session->Saves(*play.World().Resources());
      const auto request=saves->Request(c.kind=="SAVE_SLOT"?"save":"load",c.name,c.name,"{}",error);
      Require(request!=0,"slot request rejected: "+error);
     }
    }
    if(c.kind=="SCREENSHOT"){std::filesystem::path output(c.path);if(output.has_parent_path())std::filesystem::create_directories(output.parent_path());std::vector<unsigned char> pixels;renderer.CaptureFrame(window.Width(),window.Height(),pixels);Require(WriteRgbPng(c.path,window.Width(),window.Height(),pixels),"capture failed "+c.path);std::printf("[TestHarness] Wrote screenshot: %s\n",c.path.c_str());}
    if(c.kind=="EXPECT_VIEWPORT"){const auto& world=play.World();Require(window.Width()==c.width&&window.Height()==c.height&&world.viewportWidth==c.width&&world.viewportHeight==c.height,"window/gameplay viewport expectation failed");}
    if(c.kind=="EXPECT_POINTER"){const auto p=window.Input().Pointer();Require(std::abs(p.x-c.value)<1e-5f&&std::abs(p.y-c.other)<1e-5f&&p.down==(c.down!=0),"gameplay pointer expectation failed");}
    if(c.kind=="EXPECT_TOUCHES")Require(window.Input().Touches().size()==std::size_t(c.value),"gameplay touch count expectation failed");
    if(c.kind=="EXPECT_AXIS")Require(std::abs(window.Input().Axis(c.name)-c.value)<1e-5f,"axis expectation failed "+c.name);
    if(c.kind=="EXPECT_HELD")Require(window.Input().Action(c.name).held==(c.value!=0),"held expectation failed "+c.name);
    if(c.kind=="EXPECT_SCENE")Require(play.World().SceneControl()&&play.World().SceneControl()->Current()==c.name,"scene expectation failed "+c.name);
    if(c.kind=="EXPECT_QUIT")Require(play.QuitRequested(),"expected quit was not requested by frame "+std::to_string(frame));
    if(c.kind=="EXPECT_NO_QUIT")Require(!play.QuitRequested(),"unexpected quit at frame "+std::to_string(frame));
    if(c.kind=="EXPECT_PAUSED")Require(play.IsPaused()==(c.value!=0),"pause expectation failed");
   }
   if(script.realtime||script.presentAll){
    window.SwapBuffers();
    play.FrameRate().Presented();
   }
   if(script.presentAll){
    // Keep synthetic simulation time independent of this observer. Interval
    // includes work after the previous swap, including harness telemetry.
    const auto now=SDL_GetPerformanceCounter();
    const double ms=1000./double(SDL_GetPerformanceFrequency());
    const auto& clock=play.LastClockState();
    const auto& stats=renderer.Stats();
    const auto& camera=stats.staticCamera;
    const auto& shadow=stats.staticShadow;
    const auto& casters=stats.staticCasters;
    std::fprintf(stderr,"[HarnessPresent] frame=%d intervalMs=%.6f activeMs=%.6f steps=%d clipped=%.9g "
                 "discarded=%.9g capped=%d width=%d height=%d interval=%d visible=%u draws=%u triangles=%u "
                 "shadows=%u lights=%u particles=%u capture=%d "
                 "cameraInputs=%u cameraVisits=%u cameraLeaves=%u cameraBranchesRejected=%u "
                 "cameraVisible=%u cameraDraws=%u cameraTriangles=%u "
                 "shadowInputs=%u shadowVisits=%u shadowLeaves=%u shadowBranchesRejected=%u "
                 "shadowVisible=%u shadowDraws=%u shadowTriangles=%u "
                 "casterInputs=%u casterVisits=%u casterLeaves=%u casterBranchesRejected=%u "
                 "cameraLods=%u cameraReduced=%u cameraLodHash=%u cameraGrids=%u cameraGridHash=%u "
                 "shadowLods=%u shadowReduced=%u shadowLodHash=%u shadowGrids=%u shadowGridHash=%u "
                 "depthDraws=%u depthTriangles=%u singleDepthDraws=%u solidDraws=%u "
                 "distantGroups=%u distantCommands=%u distantTriangles=%u\n",
                 frame,previousSwap?double(now-previousSwap)*ms:0.,double(now-begin)*ms,
                 play.LastFixedStepsThisFrame(),clock.incomingClippedSeconds,clock.discardedSeconds,
                 int(clock.capReached),window.Width(),window.Height(),GraphicsGetSwapInterval(),
                 stats.renderablesVisible,stats.drawCalls,stats.triangles,stats.shadowPasses,
                 stats.dynamicLights,stats.particlesSubmitted,int(capture),
                 camera.inputs,camera.visited,camera.leafTests,camera.branchesRejected,
                 camera.visible,camera.draws,camera.triangles,
                 shadow.inputs,shadow.visited,shadow.leafTests,shadow.branchesRejected,
                 shadow.visible,shadow.draws,shadow.triangles,
                 casters.inputs,casters.visited,casters.leafTests,casters.branchesRejected,
                 stats.cameraDetail.meshes,stats.cameraDetail.reduced,stats.cameraDetail.meshHash,
                 stats.cameraDetail.grids,stats.cameraDetail.gridHash,
                 stats.shadowDetail.meshes,stats.shadowDetail.reduced,stats.shadowDetail.meshHash,
                 stats.shadowDetail.grids,stats.shadowDetail.gridHash,
                 stats.depthDraws,stats.depthTriangles,stats.singleDepthDraws,stats.solidDraws,
                 stats.distantGroups,stats.distantCommands,stats.distantTriangles);
    previousSwap=now;
   }
   const Command *expectedError = nullptr;
   for(const auto& c:script.commands)if(c.kind=="EXPECT_BOUNDARY_ERROR"&&c.begin==frame){
    Require(!expectedError&&!c.name.empty(),"expected one nonempty boundary error per frame");
    expectedError=&c;
   }
   auto advance = [&]{
    try { if(afterFrame)afterFrame(); }
    catch(const TestBoundaryError& e){
     if(!expectedError || expectedError->name!=e.what())throw;
     std::printf("[TestHarness] expected boundary error at frame %d: %s\n",frame,e.what());
     expectedError=nullptr;
    }
   };
   advance();
   // Zero-clock application frames advance the SAME outer services. They are
   // individually profiled; fixed simulation does not run while waiting.
   for(const auto& c:script.commands)if(c.kind=="WAIT_SERVICES"&&c.begin==frame){
    Require(bool(servicesReady)&&c.value>0&&c.value<=60000,"WAIT_SERVICES requires application services and a 1..60000ms bound");
    // A zero-clock service frame overwrites LastFixedStepsThisFrame().
    // Preserve the original count separately from the legacy CSV columns.
    std::printf("[TestHarness] before %s wait at frame %d fixed steps %d\n",
                c.name.c_str(),frame,play.LastFixedStepsThisFrame());
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(int(c.value));unsigned waits=0;
    const bool traceBindings=std::getenv("JUDAS_TRACE_BINDINGS")!=nullptr;
    frameProfile.End();
    auto ready=[&]{
     if(!servicesReady(c.name))return false;
     if(!c.entity)return true;
     if(auto* session=play.World().NetworkIfLoaded())
      for(const auto& entry:session->Entries())
       if(entry.entity==c.entity&&entry.state==c.path)return true;
     return false;
    };
    while(!ready()){
     Require(!play.QuitRequested(),"quit requested before service completed: "+c.name);
     Require(std::chrono::steady_clock::now()<deadline,"service wait timed out: "+c.name+
         (c.entity?" entity "+std::to_string(c.entity):"")+" at scripted frame "+std::to_string(frame));
     ProfileFrame waitProfile("scripted service wait");if(beforeFrame)beforeFrame();window.BeginTestFrame();
     // The number of zero-clock UI frames depends on I/O completion.
     // Boundary callbacks from advance() still belong to the ordered replay.
     if(traceBindings)std::fputs("JudasJSWait begin\n",stderr);
     play.Frame(window,renderer,0,false);
     if(traceBindings)std::fputs("JudasJSWait end\n",stderr);
     if(auto* scripts=play.World().Scripts();scripts&&!scripts->Diagnostics().empty())throw std::runtime_error("script callback failed during service wait: "+scripts->Diagnostics().front().message);
     advance();++waits;SDL_Delay(1);
    }
    std::printf("[TestHarness] service %s ready after %u wait frames at frame %d\n",c.name.c_str(),waits,frame);
   }
   Require(!expectedError,"missing expected boundary error at frame "+std::to_string(frame));
   if(quit(frame))break;
   if(script.logEvery&&frame%script.logEvery==0){auto& world=play.World();glm::vec3 p=world.view?world.view->pose.position:glm::vec3(0),v(0);bool supported=false;glm::vec3 up=world.view?world.view->pose.rotation*glm::vec3(0,1,0):glm::vec3(0,1,0);
    if(!script.entity.empty()){EntityId id=std::stoull(script.entity);auto* d=world.RuntimeDefinition(id);Require(d,"selected entity is unavailable");const auto pose=world.PresentedTransform(id,d->transform,1);p=pose.position;up=pose.rotation*glm::vec3(0,1,0);if(auto* m=world.RuntimeCharacter(id)){v=m->result.velocity;supported=m->result.supported;}else v=world.Physics().GetLinearVelocity(world.RuntimeBody(id));}
    const auto g=world.Gravity().Sample(p);
    std::printf("%d,%.5f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%d,%d,%d",frame,frame*script.seconds,p.x,p.y,p.z,up.x,up.y,up.z,supported,v.x,v.y,v.z,g.x,g.y,g.z,0,frame,play.LastFixedStepsThisFrame(),play.IsPaused());
    for(auto& b:world.DynamicBodies()){auto pos=b.GetPosition(),vel=world.Physics().GetLinearVelocity(b.Handle());std::printf(",%.6f,%.6f,%.6f,%.6f,%.6f,%.6f",pos.x,pos.y,pos.z,vel.x,vel.y,vel.z);}std::printf("\n");
   }
  }
  if(std::getenv("JUDAS_METADATA_TRACE")){auto work=play.World().MetadataStats();auto json=ScriptSystem::MetadataStats();std::printf("[TestHarness] metadata lookups=%llu rebuilds=%llu copies=%llu JSON-contexts=%llu reference-inspections=%llu\n",(unsigned long long)work.lookups,(unsigned long long)work.indexRebuilds,(unsigned long long)work.definitionsCopied,(unsigned long long)json.parserConstructions,(unsigned long long)json.referenceInspections);}
  if(physicsDebug){
   for(const auto& c:script.commands)if(c.kind=="DEBUG_EXPECT")Require(physicsDebug->Count(c.name)>=std::size_t(c.value),"physics debug phase count failed: "+c.name);
   Require(debugAction==script.debugActions.size(),"unconsumed physics debugger commands");physicsDebug->Export();play.SetPhysicsDebugger({});
  }
  window.SetTestInputMode(false);return 0;
 }catch(const std::exception& e){std::fprintf(stderr,"[TestHarness] %s\n",e.what());window.SetTestInputMode(false);return 1;}
}
