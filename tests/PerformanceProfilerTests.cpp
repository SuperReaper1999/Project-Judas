#include "PerformanceProfiler.h"
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <filesystem>
#include <mutex>
#include <new>
#include <thread>
static std::atomic<bool> countAllocations{false};static std::atomic<unsigned> allocations{0};
void* operator new(std::size_t n){if(countAllocations)++allocations;if(void* p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void operator delete(void* p)noexcept{std::free(p);}void operator delete(void* p,std::size_t)noexcept{std::free(p);}
int main(){unsigned checks=0,failed=0;auto check=[&](bool v,const char* msg){++checks;failed+=!v;std::printf("%s %s\n",v?"PASS":"FAIL",msg);};auto& p=PerformanceProfiler::Get();
 auto initial=p.Diagnostics();check(!p.Enabled()&&!p.Frozen()&&!initial.droppedEvents&&!initial.exhaustedLabels&&!initial.exhaustedNodes&&!initial.exhaustedThreads&&!initial.incompleteScopes&&!initial.openScopes&&!initial.truncatedFrames&&!initial.gpuDropped&&!initial.nestedFrames,"fresh profiler lanes and counters retain zero initialization");
 p.Enable(true);p.Clear();p.RegisterThread("Test main");
 ProfileLabel a("Parent A"),b("Child"),c("Parent C"),sum("Sum"),latest("Latest"),maximum("Maximum");
 p.BeginFrame("headless",false,100);{ProfileScope parent(a,false,110);{ProfileScope child(b,false,130);child.End(170);}parent.End(190);}p.EndFrame(200);
 auto f=p.History().back();check(f.scopes.size()==2,"nested scopes recorded without GL/editor");check(f.scopes[0].end-f.scopes[0].start==40&&f.scopes[1].exclusive==40,"inclusive/exclusive use deterministic thread durations");check(f.coverage==80&&f.unattributed==20,"outer boundaries retain unattributed time");
 p.BeginFrame("headless",false,300);{ProfileScope parent(c,false,310);{ProfileScope child(b,true,320);child.End(360);}parent.End(390);}p.Counter(sum,2,ProfileCounterMode::Sum);p.Counter(sum,3,ProfileCounterMode::Sum);p.Counter(latest,4,ProfileCounterMode::Latest);p.Counter(latest,7,ProfileCounterMode::Latest);p.Counter(maximum,9,ProfileCounterMode::Maximum);p.Counter(maximum,8,ProfileCounterMode::Maximum);p.FixedState(.02,true,.12,false);p.FixedStep(330,340,1./60);p.FixedStep(350,365,1./60);p.EndFrame(400);
 auto g=p.History().back();check(f.scopes[0].node!=g.scopes[0].node,"same child label under different parents does not merge");check(g.waiting==40,"nested waits are separately accounted");check(g.fixed.size()==2&&g.capReached&&g.discardedSeconds==.12,"multiple fixed steps and actual backlog/cap are retained");check(g.counters.size()==3&&g.counters[0].value==5&&g.counters[1].value==7&&g.counters[2].value==9,"sum/latest/maximum counter semantics");
 p.BeginFrame("paused",false,500);p.FixedState(0,false,0,true);p.EndFrame(600);auto paused=p.History().back();check(paused.fixed.empty()&&paused.paused,"paused frame has zero fixed steps");
 auto previous=p.History().size();p.BeginFrame("boundary",false,700);{ProfileScope scope(a,false,710);p.Freeze(true);scope.End(750);}p.EndFrame(800);check(p.History().size()==previous&&p.Diagnostics().incompleteScopes>0,"freeze does not publish incomplete cross-boundary scopes");p.Freeze(false);
 p.BeginFrame("clear",false,900);{ProfileScope scope(a,false,910);p.Clear();scope.End(950);}p.EndFrame(1000);check(p.History().size()==1&&p.History().back().incomplete,"clear preserves open-stack safety and marks capture boundary");
 p.Clear();p.BeginFrame("startup",true,1000);{ProfileScope startup(a,false,1010);startup.End(40'001'000);}p.EndFrame(40'001'100);auto frozenSpike=p.Spikes().back();
 for(unsigned i=0;i<130;++i){p.BeginFrame("wrap",false,50'000'000+i*1000);{ProfileScope scope(a,false,50'000'010+i*1000);scope.End(50'000'500+i*1000);}p.EndFrame(50'000'800+i*1000);}
 check(p.History().size()==ProfileLimits::Frames,"frame history is bounded and wraps");check(p.Startup().startup&&p.Startup().scopes.size()==1,"startup is retained separately after ordinary history wraps");check(p.Spikes().back().id==frozenSpike.id&&frozenSpike.scopes.size()==1,"spike owns its data after ring wrapping");check(p.Summary().frames==120&&p.Summary().maximum>0,"bounded statistical window is explicit");
 p.Clear();p.BeginFrame("gpu",false,200'000'000);p.GPUAvailability(true,"synthetic test only");auto source=p.FrameId();auto token=p.GPUPending("camera",42);p.EndFrame(200'000'100);p.BeginFrame("later",false,200'001'000);p.EndFrame(200'001'100);p.GPUComplete(source,token,1.25,7000,1257000);auto h=p.History();check(!h[0].gpu[0].pending&&h[0].gpu[0].frame==source&&h[1].gpu.empty(),"delayed GPU result updates its original frame only");check(h[0].gpu[0].submitted>0&&h[0].gpu[0].gpuStart==7000&&h[0].gpu[0].gpuEnd==1257000,"GPU submission and device-clock endpoints retain independent timeline provenance");p.Freeze(true);p.GPUComplete(source,token,2);check(p.History()[0].gpu[0].milliseconds==1.25,"GPU arrival cannot mutate frozen capture");p.Freeze(false);p.GPUAvailability(false,"headless");
 std::mutex mutex;std::condition_variable cv;bool started=false,finish=false;
 p.Clear();p.BeginFrame("worker start");std::thread worker([&](){p.RegisterThread("Worker test");{ProfileScope scope(a);p.Counter(sum,11,ProfileCounterMode::Sum);{std::lock_guard<std::mutex> l(mutex);started=true;}cv.notify_one();{std::unique_lock<std::mutex> l(mutex);cv.wait(l,[&](){return finish;});}}p.ReleaseThread();});{std::unique_lock<std::mutex> l(mutex);cv.wait(l,[&](){return started;});}auto workerFrame=p.FrameId();p.EndFrame();
 check(p.History().back().counters.size()==1&&p.History().back().counters[0].value==11,"cross-frame worker counters publish before the enclosing scope completes");
 p.BeginFrame("worker completion");{std::lock_guard<std::mutex> l(mutex);finish=true;}cv.notify_one();worker.join();p.EndFrame();auto work=p.History().back();check(work.scopes.size()==1&&work.scopes[0].originFrame==workerFrame&&work.scopes[0].thread!=work.mainThread,"cross-frame workers retain lane/time/source frame rather than main nesting");
 p.Clear();p.BeginFrame("hot allocation");{ProfileScope warm(a);{ProfileScope warmChild(b);}}allocations=0;countAllocations=true;for(unsigned i=0;i<1000;++i){ProfileScope warm(a);{ProfileScope child(b);}}countAllocations=false;p.EndFrame();check(allocations==0,"warmed hot native scopes allocate no heap memory");
 // High-frequency counters must not crowd physical timings out of a lane.
 p.Clear();auto beforeCounters=p.Diagnostics();p.BeginFrame("dense counters");
 allocations=0;countAllocations=true;
 for(unsigned i=0;i<100000;++i){p.Counter(sum,1,ProfileCounterMode::Sum);p.Counter(latest,double(i),ProfileCounterMode::Latest);p.Counter(maximum,double(i%97),ProfileCounterMode::Maximum);}
 countAllocations=false;p.EndFrame();auto dense=p.History().back();
 check(dense.counters.size()==3&&dense.counters[0].value==100000&&dense.counters[1].value==99999&&dense.counters[2].value==96,"dense per-lane counter reduction retains sum/latest/maximum");
 check(p.Diagnostics().droppedEvents==beforeCounters.droppedEvents&&p.Diagnostics().truncatedFrames==beforeCounters.truncatedFrames,"300000 counter observations retain complete bounded-frame coverage");
 check(allocations==0,"dense counter recording allocates no heap memory");
 p.Clear();p.BeginFrame("mixed counter modes");p.Counter(sum,1,ProfileCounterMode::Sum);p.Counter(sum,2,ProfileCounterMode::Latest);p.Counter(sum,3,ProfileCounterMode::Latest);p.EndFrame();
 check(p.History().back().counters.size()==1&&p.History().back().counters[0].value==6,"counter batches preserve the frame's first reduction mode across mixed observations");
 p.Clear();p.BeginFrame("cleared counters");p.Counter(sum,123,ProfileCounterMode::Sum);p.Clear();p.Counter(sum,7,ProfileCounterMode::Sum);p.EndFrame();
 check(p.History().back().counters.size()==1&&p.History().back().counters[0].value==7,"clear invalidates pending counters without contaminating the next epoch");
 p.Clear();p.BeginFrame("overflow");for(unsigned i=0;i<10000;++i){ProfileScope scope(a);}p.EndFrame();auto d=p.Diagnostics();check(d.droppedEvents>0&&d.truncatedFrames>0&&p.History().back().scopes.size()==ProfileLimits::FrameEvents,"lane/history saturation is bounded and visible");
 p.Enable(false);auto old=p.Diagnostics();{ProfileScope noScope(a);}check(p.Diagnostics().droppedEvents==old.droppedEvents,"disabled recording performs no registration or event write");p.Enable(true);p.Clear();p.BeginFrame("world");p.Boundary("Test world boundary");p.EndFrame();check(!p.History().back().boundaries.empty(),"world lifecycle markers contain owned names only");std::string error;const auto report=(std::filesystem::temp_directory_path()/"judas-m56-headless.json").string();check(p.Export(report,error),"structured headless report exports");std::ifstream input(report);std::string json((std::istreambuf_iterator<char>(input)),{});check(json.find("steady monotonic nanoseconds")!=std::string::npos&&json.find("unattributed_ns")!=std::string::npos,"headless report states units and incomplete/unknown accounting");
 // Latest observations use timestamps, not the order independent lanes drain.
 p.Clear();p.BeginFrame("concurrent counters");ProfileLabel latestWorker("Concurrent latest");started=finish=false;
 std::thread first([&](){p.RegisterThread("Concurrent first");{ProfileScope scope(a);p.Counter(latestWorker,1,ProfileCounterMode::Latest);{std::lock_guard<std::mutex> lock(mutex);started=true;}cv.notify_one();{std::unique_lock<std::mutex> lock(mutex);cv.wait(lock,[&](){return finish;});}}p.ReleaseThread();});
 {std::unique_lock<std::mutex> lock(mutex);cv.wait(lock,[&](){return started;});}
 std::thread second([&](){p.RegisterThread("Concurrent second");{ProfileScope scope(a);}p.ReleaseThread();});
 p.Counter(latestWorker,7,ProfileCounterMode::Latest);{std::lock_guard<std::mutex> lock(mutex);finish=true;}cv.notify_one();first.join();second.join();p.EndFrame();
 auto concurrent=p.History().back();check(concurrent.scopes.size()==2&&concurrent.scopes[0].thread!=concurrent.scopes[1].thread,"simultaneous producers retain independent bounded lanes");check(concurrent.counters.size()==1&&concurrent.counters[0].value==7,"latest across workers follows observation time, not lane drain order");
 // Paired native instrumentation cost: bounded batches, no intentional overflow,
 // no sleeps, no claim that machine scheduling noise is a correctness failure.
 for(unsigned trial=0;trial<4;++trial){bool enabled=trial==1||trial==2;p.Enable(enabled);p.Clear();auto begin=PerformanceProfiler::Now();
  for(unsigned frame=0;frame<160;++frame){ProfileFrame measured("Native overhead");for(unsigned i=0;i<200;++i){ProfileScope outer(a);{ProfileScope child(b);}}}
  double elapsed=double(PerformanceProfiler::Now()-begin)/1e6;std::printf("M56 native trial %u enabled %u: %.6f ms/frame including collection; %.3f ns/scope including collection (400 scopes/frame)\n",trial,unsigned(enabled),elapsed/160,elapsed*1e6/(160*400));
 }
 p.Enable(true);
#ifdef _WIN32
 _putenv_s("JUDAS_PROFILE", "1");_putenv_s("JUDAS_PROFILE_DEPTH", "2");
#else
 setenv("JUDAS_PROFILE", "1", 1);setenv("JUDAS_PROFILE_DEPTH", "2", 1);
#endif
 p.ConfigureEnvironment("bounded whole-frame capture");p.Clear();auto beforeDepth=p.Diagnostics();p.BeginFrame("coarse",false,100);{ProfileScope root(a,false,110);{ProfileScope child(b,false,120);{ProfileScope omitted(c,false,130);omitted.End(140);}child.End(150);}root.End(180);}p.EndFrame(200);
 auto coarse=p.History().back();check(coarse.scopes.size()==2&&coarse.coverage==70&&p.Diagnostics().droppedEvents==beforeDepth.droppedEvents,"explicit coarse depth preserves enclosing timing without overflowing or unbalancing scopes");
#ifdef _WIN32
 _putenv_s("JUDAS_PROFILE_DEPTH", "");
#else
 unsetenv("JUDAS_PROFILE_DEPTH");
#endif
 // Synthetic frame starts isolate a slow interval even when EndFrame itself
 // is cheap. Keep running beyond the history length to check ownership.
 const auto file=std::filesystem::absolute("build/m56-hitch-"+std::to_string(p.Now())+".json");
 std::filesystem::create_directories(file.parent_path());
 auto output=[&](const char* value){
#ifdef _WIN32
     _putenv_s("JUDAS_HITCH_OUTPUT",value);
#else
     if(*value)setenv("JUDAS_HITCH_OUTPUT",value,1);
     else unsetenv("JUDAS_HITCH_OUTPUT");
#endif
 };
 output(file.string().c_str());
 for(int length:{125,132,300}){
     p.Clear();
     std::uint64_t trigger=0,token=0;
     {
         ProfileRun run("standalone");
         std::uint64_t stamp=100;
         for(int i=0;i<length;++i){
             p.BeginFrame("standalone",i==0,stamp);
             if(i==130){trigger=p.FrameId();token=p.GPUPending("hitch camera",1);}
             if(i==131)p.GPUComplete(trigger,token,8.25);
             p.EndFrame(stamp+100);
             stamp+=(i==0||i==10||i==130||i==134||i==280)?25'000'000:16'670'000;
         }
     }
     if(!trigger){
         check(!std::filesystem::exists(file),"startup, warmup and exact budget do not trigger");
         continue;
     }
     std::ifstream input(file);
     const std::string data((std::istreambuf_iterator<char>(input)),{});
     const auto key=[](std::uint64_t id){return "\"id\":"+std::to_string(id)+",\"world_boundary_id\":";};
     check(data.find("\"hitch\":{\"frame\":"+std::to_string(trigger)+",\"interval_ns\":25000000")!=std::string::npos,
           "first slow interval belongs to its originating frame");
     check(data.find(key(trigger-16))!=std::string::npos&&data.find(key(trigger-17))==std::string::npos&&
           data.find(key(trigger+(length==132?1:16)))!=std::string::npos&&data.find(key(trigger+17))==std::string::npos,
           "bounded pre-roll and post-roll survive shutdown or history wrap");
     check(data.find("hitch camera")!=std::string::npos&&data.find("8.25")!=std::string::npos,
           "delayed GPU result survives in the independent recording");
     input.close();
     std::filesystem::remove(file);
 }
 output("");
 p.ConfigureEnvironment("full capture");
 unsigned exhausted=0;for(unsigned i=0;i<ProfileLimits::Labels+10;++i)if(!p.Intern("synthetic bounded "+std::to_string(i)))++exhausted;check(exhausted>0&&p.Diagnostics().exhaustedLabels>0,"unique script-like labels cannot grow storage indefinitely");
 p.Enable(false);std::printf("M56 profiler %u checks %u failures; reserved %zu bytes\n",checks,failed,p.ReservedBytes());return failed?1:0;
}
