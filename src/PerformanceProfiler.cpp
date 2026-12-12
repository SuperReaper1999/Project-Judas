#include "PerformanceProfiler.h"
#include "PhysicsDebugClock.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <numeric>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <unistd.h>
#endif

namespace {
struct Event {unsigned kind=0,node=0,parent=0,depth=0;std::uint64_t thread=0,frame=0,start=0,end=0,exclusive=0;bool wait=false;};
struct Open {unsigned node=0,parent=0;std::uint64_t sequence=0,epoch=0,start=0,children=0,frame=0;bool wait=false;};
struct Cache {std::uint64_t key=0;unsigned node=0;};
struct PendingCounter {double sum=0,maximum=0,latest=0;std::uint64_t observed=0;unsigned mode=0;bool active=false;};
struct Lane {
    // Keep each lane's existing member initialization in a constructor call.
    // Nested aggregate initialization of all lanes exhausts MSVC's compiler
    // heap even with optimization disabled; this changes no buffer or value.
    Lane() noexcept {}
    std::atomic<bool> claimed{false};std::uint64_t id=0;char name[64]{};
    std::array<Event,ProfileLimits::LaneEvents> events{};
    std::atomic<std::uint64_t> write{0},read{0};
    std::array<Open,ProfileLimits::Depth> stack{};unsigned depth=0;std::uint64_t sequence=0;
    // Counters use a bounded per-lane mailbox, independently of scope completion.
    // A short lane-local lock protects snapshot handoff, never engine state.
    std::mutex counterMutex;
    std::array<PendingCounter,ProfileLimits::Labels> counters{};
    std::array<unsigned,ProfileLimits::Labels> pending{};unsigned pendingCount=0;std::uint64_t counterEpoch=0;
    std::array<Cache,8192> cache{};std::atomic<unsigned> open{0};
};
thread_local int localLane=-1;
thread_local unsigned recordingPauseDepth=0;
std::string quote(std::string_view text){std::string out="\"";for(unsigned char c:text){if(c=='"'||c=='\\'){out+='\\';out+=char(c);}else if(c=='\n')out+="\\n";else if(c=='\r')out+="\\r";else if(c=='\t')out+="\\t";else if(c<32){char b[7];std::snprintf(b,sizeof b,"\\u%04x",c);out+=b;}else out+=char(c);}return out+'"';}
std::uint64_t coverage(std::vector<std::pair<std::uint64_t,std::uint64_t>> intervals){if(intervals.empty())return 0;std::sort(intervals.begin(),intervals.end());std::uint64_t total=0,a=intervals[0].first,b=intervals[0].second;for(auto p:intervals){if(p.first>b){total+=b-a;a=p.first;b=p.second;}else b=std::max(b,p.second);}return total+b-a;}
}
namespace {
struct HitchInfo {
    std::uint64_t frame=0,interval=0,budget=16'670'000;
};
bool WriteProfile(const std::string& path,std::string& error,bool enabled,bool frozen,unsigned depth,
                  const ProfileDiagnostics& stats,const ProfileFrameSnapshot& startup,
                  const std::vector<ProfileFrameSnapshot>& frames,
                  const std::vector<ProfileFrameSnapshot>& spikes,const HitchInfo* hitch);

// Main-thread state. Only an owned, immutable slice crosses to the writer.
struct HitchRecorder {
    static constexpr unsigned Before=16,After=16,Resolve=4,Warmup=120;
    static_assert(Before+1+After+Resolve<ProfileLimits::Frames);
    std::string path;
    HitchInfo info;
    unsigned consecutive=0,depth=4;
    std::uint64_t first=0;
    std::thread writer;
    ~HitchRecorder(){Join();}
    void Join(){if(writer.joinable())writer.join();}
    void Reset(){info.frame=first=consecutive=0;}
    void Configure(){
        Join();
        Reset();
        info={};
        const char* file=std::getenv("JUDAS_HITCH_OUTPUT");
        path=file?file:"";
        if(path.empty())return;
        const char* normal=std::getenv("JUDAS_PROFILE_OUTPUT");
        if(normal&&path==normal){
            std::fprintf(stderr,"Hitch recorder needs a separate output path\n");
            path.clear();
            return;
        }
        if(const char* value=std::getenv("JUDAS_HITCH_MS")){
            char* end=nullptr;
            const double ms=std::strtod(value,&end);
            if(end!=value&&!*end&&std::isfinite(ms)&&ms>=0.001&&ms<=60000)
                info.budget=std::uint64_t(std::llround(ms*1e6));
            else std::fprintf(stderr,"Invalid JUDAS_HITCH_MS, using 16.67 ms\n");
        }
    }
    void Save(PerformanceProfiler& profiler,std::uint64_t last){
        if(!info.frame||path.empty())return;
        auto file=std::move(path);
        path.clear();
        try {
            std::vector<ProfileFrameSnapshot> frames;
            frames.reserve(Before+1+After);
            for(auto id=first;id<=std::min(last,info.frame+After);++id){
                auto snapshot=profiler.Snapshot(id);
                if(snapshot.id==id)frames.push_back(std::move(snapshot));
            }
            writer=std::thread([file=std::move(file),frames=std::move(frames),trigger=info,
                                stats=profiler.Diagnostics(),level=depth]{
                try {
                    std::string error;
                    if(!WriteProfile(file,error,true,false,level,stats,{},frames,{},&trigger))
                        std::fprintf(stderr,"Hitch recorder: %s\n",error.c_str());
                    else std::fprintf(stderr,"Hitch frame %llu (%.3f ms) saved to %s\n",
                        static_cast<unsigned long long>(trigger.frame),trigger.interval/1e6,file.c_str());
                }catch(const std::exception& e){std::fprintf(stderr,"Hitch export failed: %s\n",e.what());}
            });
        }catch(const std::exception& e){std::fprintf(stderr,"Hitch capture failed: %s\n",e.what());}
    }
    void Observe(PerformanceProfiler& profiler,const ProfileFrameSnapshot& f){
        if(path.empty())return;
        if(info.frame){
            if(f.id>=info.frame+After+Resolve)Save(profiler,f.id);
            return;
        }
        const std::string_view mode=f.mode;
        if(f.startup||f.paused||f.incomplete||mode=="host shutdown"||
           mode=="editor edit"||mode=="scripted service wait"){
            consecutive=0;
            return;
        }
        if(!f.interval)consecutive=0;
        if(consecutive<Warmup){++consecutive;return;}
        // interval belongs to the preceding frame, including waits after EndFrame.
        if(f.interval<=info.budget)return;
        info.frame=f.id-1;
        info.interval=f.interval;
        first=info.frame-Before;
    }
};
HitchRecorder& Recorder(){static HitchRecorder recorder;return recorder;}
}
struct PerformanceProfiler::Impl {
    std::atomic<bool> enabled{false},frozen{false},scripts{true};std::atomic<std::uint64_t> epoch{1},frame{0},world{0};
    std::array<Lane,ProfileLimits::Threads> lanes{};
    std::mutex registration;
    std::array<std::array<char,128>,ProfileLimits::Labels> labels{};unsigned labelCount=1;
    struct Node {unsigned label=0,parent=0;};std::array<Node,ProfileLimits::Nodes> nodes{};unsigned nodeCount=1;
    std::atomic<std::uint64_t> eventsDropped{0},labelsDropped{0},nodesDropped{0},threadsDropped{0},incomplete{0},truncated{0},gpuDropped{0},nested{0};
    std::uint64_t nextThread=0,nextStep=0,nextGPU=0,previousStart=0,lastMemory=0,rss=0,virtualBytes=0;
    std::uint64_t frameEpoch=0;unsigned maxDepth=ProfileLimits::Depth;bool inFrame=false,gpuAvailable=false;std::string gpuStatus="No renderer/context",mode;
    ProfileFrameSnapshot current,startup;
    std::array<ProfileFrameSnapshot,ProfileLimits::Frames> history{};unsigned historySize=0,historyNext=0;
    std::array<ProfileFrameSnapshot,ProfileLimits::Spikes> spikes{};unsigned spikeSize=0,spikeNext=0;
    std::uint64_t spikeThreshold=33'333'333;
    void Push(Lane& lane,const Event& e){auto w=lane.write.load(std::memory_order_relaxed);if(w-lane.read.load(std::memory_order_acquire)>=lane.events.size()){++eventsDropped;return;}lane.events[w%lane.events.size()]=e;lane.write.store(w+1,std::memory_order_release);}
    void DiscardCounters(Lane& lane){for(unsigned n=0;n<lane.pendingCount;++n)lane.counters[lane.pending[n]].active=false;lane.pendingCount=0;}
    unsigned NodeFor(Lane& lane,unsigned label,unsigned parent){std::uint64_t key=(std::uint64_t(parent)<<32)|label;auto slot=(key*11400714819323198485ull)>>51;
        for(unsigned n=0;n<lane.cache.size();++n){auto& c=lane.cache[(slot+n)%lane.cache.size()];if(c.key==key)return c.node;if(!c.key){std::lock_guard<std::mutex> lock(registration);unsigned id=0;for(unsigned i=1;i<nodeCount;++i)if(nodes[i].label==label&&nodes[i].parent==parent){id=i;break;}if(!id){if(nodeCount==nodes.size()){++nodesDropped;return 0;}id=nodeCount++;nodes[id]={label,parent};}c={key,id};return id;}}
        ++nodesDropped;return 0;
    }
};
PerformanceProfiler& PerformanceProfiler::Get(){static PerformanceProfiler profiler;return profiler;}
PerformanceProfiler::PerformanceProfiler():m(new Impl){}
PerformanceProfiler::~PerformanceProfiler()=default;
std::uint64_t PerformanceProfiler::Now(){return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
bool PerformanceProfiler::Active()const{return !recordingPauseDepth&&m->enabled.load(std::memory_order_relaxed)&&!m->frozen.load(std::memory_order_relaxed);}
void PerformanceProfiler::PauseThreadRecording(bool pause){if(pause)++recordingPauseDepth;else if(recordingPauseDepth)--recordingPauseDepth;}
bool PerformanceProfiler::Enabled()const{return m->enabled.load();}
bool PerformanceProfiler::Frozen()const{return m->frozen.load();}
void PerformanceProfiler::Enable(bool v){if(m->enabled.exchange(v)!=v){++m->epoch;m->previousStart=0;}}
void PerformanceProfiler::Freeze(bool v){if(m->frozen.exchange(v)!=v){++m->epoch;m->previousStart=0;}}
void PerformanceProfiler::RegisterThread(std::string_view name){
    if(localLane>=0)return;
    std::lock_guard<std::mutex> lock(m->registration);
    for(unsigned i=0;i<m->lanes.size();++i){auto& l=m->lanes[i];
        if(l.claimed.load()||l.read.load()!=l.write.load())continue;
        std::lock_guard<std::mutex> counters(l.counterMutex);
        if(l.counterEpoch!=m->epoch.load())m->DiscardCounters(l);
        if(l.pendingCount)continue;
        l.claimed=true;l.id=++m->nextThread;std::snprintf(l.name,sizeof l.name,"%.*s",int(std::min(name.size(),sizeof l.name-1)),name.data());l.depth=0;l.open=0;localLane=int(i);return;
    }
    ++m->threadsDropped;
}
void PerformanceProfiler::ReleaseThread(){if(localLane<0)return;auto& l=m->lanes[unsigned(localLane)];m->incomplete+=l.depth;l.depth=0;l.open=0;l.claimed.store(false,std::memory_order_release);localLane=-1;}
std::uint32_t PerformanceProfiler::Intern(std::string_view name){if(!Active())return 0;std::lock_guard<std::mutex> lock(m->registration);if(name.empty()||name.size()>=128){++m->labelsDropped;return 0;}for(unsigned i=1;i<m->labelCount;++i)if(name==m->labels[i].data())return i;if(m->labelCount==m->labels.size()){++m->labelsDropped;return 0;}unsigned id=m->labelCount++;std::memcpy(m->labels[id].data(),name.data(),name.size());m->labels[id][name.size()]=0;return id;}
std::uint32_t PerformanceProfiler::Label(ProfileLabel& l){if(!Active())return 0;auto id=l.id.load(std::memory_order_relaxed);if(id==UINT32_MAX)return 0;if(!id){id=Intern(l.name);l.id.store(id?id:UINT32_MAX,std::memory_order_relaxed);}return id;}
PerformanceProfiler::Token PerformanceProfiler::Begin(std::uint32_t label,bool wait,std::uint64_t stamp){if(!label||!Active())return {};if(localLane<0)RegisterThread("CPU thread");if(localLane<0)return {};auto& l=m->lanes[unsigned(localLane)];if(l.depth>=m->maxDepth&&m->maxDepth<ProfileLimits::Depth)return {};if(l.depth==l.stack.size()){++m->eventsDropped;return {};}
    unsigned parent=l.depth?l.stack[l.depth-1].node:0,node=m->NodeFor(l,label,parent);if(!node)return {};unsigned depth=l.depth++;auto seq=++l.sequence;l.stack[depth]={node,parent,seq,m->epoch.load(),stamp?stamp:Now(),0,m->frame.load(),wait};l.open.store(l.depth,std::memory_order_relaxed);return {unsigned(localLane),depth,seq};}
void PerformanceProfiler::End(Token t,std::uint64_t stamp){if(!t.sequence)return;auto& l=m->lanes[t.lane];if(l.depth!=t.depth+1||l.stack[t.depth].sequence!=t.sequence){++m->incomplete;return;}auto s=l.stack[t.depth];--l.depth;l.open.store(l.depth,std::memory_order_relaxed);auto end=stamp?stamp:Now();auto duration=end>=s.start?end-s.start:0;
    if(l.depth)l.stack[l.depth-1].children+=duration;
    if(s.epoch!=m->epoch.load()||!Active()){++m->incomplete;return;}
    m->Push(l,{0,s.node,s.parent,t.depth,l.id,s.frame,s.start,end,duration>=s.children?duration-s.children:0,s.wait});}
void PerformanceProfiler::Counter(ProfileLabel& label,double value,ProfileCounterMode mode){if(!Active())return;Counter(Label(label),value,mode);}
void PerformanceProfiler::Counter(std::uint32_t label,double value,ProfileCounterMode mode){
    if(!label||!Active()||!std::isfinite(value))return;
    if(label>=ProfileLimits::Labels){++m->labelsDropped;return;}
    if(localLane<0)RegisterThread("CPU thread");if(localLane<0)return;
    auto& l=m->lanes[unsigned(localLane)];
    std::lock_guard<std::mutex> lock(l.counterMutex);
    const auto epoch=m->epoch.load();
    if(l.counterEpoch!=epoch)m->DiscardCounters(l);
    l.counterEpoch=epoch;auto& c=l.counters[label];
    if(!c.active){c={value,value,value,Now(),unsigned(mode),true};l.pending[l.pendingCount++]=label;}
    else {c.sum+=value;c.maximum=std::max(c.maximum,value);c.latest=value;c.observed=Now();}
}
bool PerformanceProfiler::BeginFrame(std::string_view mode,bool first,std::uint64_t stamp){if(!Active())return false;if(m->inFrame){++m->nested;return false;}RegisterThread("Main");m->inFrame=true;m->frameEpoch=m->epoch.load();
    // EndFrame swaps the evicted slot into current; history stays intact
    // while a new frame is open, including a mid-frame freeze.
    auto& f=m->current;f.scopes.clear();f.counters.clear();f.threads.clear();f.fixed.clear();f.gpu.clear();f.boundaries.clear();
    f.scopes.reserve(ProfileLimits::FrameEvents);f.counters.reserve(ProfileLimits::Counters);f.threads.reserve(ProfileLimits::Threads);f.fixed.reserve(ProfileLimits::Steps);f.gpu.reserve(ProfileLimits::GPU);f.boundaries.reserve(64);
    f.paused=f.capReached=f.incomplete=false;f.accumulatorSeconds=f.discardedSeconds=0;f.id=++m->frame;f.world=m->world.load();f.start=stamp?stamp:Now();f.interval=m->previousStart?f.start-m->previousStart:0;m->previousStart=f.start;f.mode=mode;f.startup=first;f.mainThread=localLane>=0?m->lanes[unsigned(localLane)].id:0;return true;}
void PerformanceProfiler::FixedState(double accumulator,bool cap,double discarded,bool paused){if(!m->inFrame||!Active())return;m->current.accumulatorSeconds=accumulator;m->current.capReached=cap;m->current.discardedSeconds=discarded;m->current.paused=paused;}
void PerformanceProfiler::FixedStep(std::uint64_t a,std::uint64_t b,double dt,std::uint64_t debuggerWait){if(!m->inFrame||!Active())return;if(m->current.fixed.size()==ProfileLimits::Steps){++m->truncated;return;}m->current.fixed.push_back({++m->nextStep,a,b,dt,debuggerWait});}
void PerformanceProfiler::Boundary(std::string_view name){++m->world;if(!Active())return;unsigned label=Intern(name);if(!label)return;if(localLane<0)RegisterThread("Main");if(localLane>=0){auto& l=m->lanes[unsigned(localLane)];m->Push(l,{2,label,0,0,l.id,m->frame.load(),Now()});}}
void PerformanceProfiler::GPUAvailability(bool v,std::string_view reason){m->gpuAvailable=v;m->gpuStatus=reason;}
std::uint64_t PerformanceProfiler::GPUPending(std::string_view pass,std::uint64_t camera){if(!Active()||!m->inFrame)return 0;if(m->current.gpu.size()==ProfileLimits::GPU){++m->gpuDropped;return 0;}auto token=++m->nextGPU;m->current.gpu.push_back({token,FrameId(),camera,ProfileName(pass),true,0,Now(),0,0});return token;}
void PerformanceProfiler::GPUComplete(std::uint64_t frame,std::uint64_t token,double ms,std::uint64_t gpuStart,std::uint64_t gpuEnd){if(!Active()||!std::isfinite(ms)||ms<0||gpuEnd<gpuStart){++m->gpuDropped;return;}bool found=false;auto update=[&](ProfileFrameSnapshot& f){if(f.id!=frame)return;for(auto& g:f.gpu)if(g.token==token){g.pending=false;g.milliseconds=ms;g.gpuStart=gpuStart;g.gpuEnd=gpuEnd;found=true;}};update(m->current);update(m->startup);for(auto& f:m->history)update(f);for(auto& f:m->spikes)update(f);if(!found)++m->gpuDropped;}
void PerformanceProfiler::DropGPU(){++m->gpuDropped;}
std::uint64_t PerformanceProfiler::FrameId()const{return m->frame.load();}
ProfileDiagnostics PerformanceProfiler::Diagnostics()const{ProfileDiagnostics d;d.droppedEvents=m->eventsDropped.load();d.exhaustedLabels=m->labelsDropped.load();d.exhaustedNodes=m->nodesDropped.load();d.exhaustedThreads=m->threadsDropped.load();d.incompleteScopes=m->incomplete.load();d.truncatedFrames=m->truncated.load();d.gpuDropped=m->gpuDropped.load();d.nestedFrames=m->nested.load();for(auto& l:m->lanes)d.openScopes+=l.open.load();return d;}
std::size_t PerformanceProfiler::ReservedBytes()const{
    std::size_t bytes=sizeof(Impl);auto add=[&](const ProfileFrameSnapshot& f){bytes+=f.scopes.capacity()*sizeof(ProfileScopeRecord)+f.counters.capacity()*sizeof(ProfileCounterRecord)+f.fixed.capacity()*sizeof(ProfileFixedRecord)+f.gpu.capacity()*sizeof(ProfileGPURecord)+f.threads.capacity()*sizeof(ProfileThreadRecord)+f.boundaries.capacity()*sizeof(ProfileName);};add(m->current);add(m->startup);for(auto& f:m->history)add(f);for(auto& f:m->spikes)add(f);return bytes;
}
void PerformanceProfiler::EndFrame(std::uint64_t stamp){if(!m->inFrame)return;auto collectionStart=Now();m->inFrame=false;auto& f=m->current;f.end=stamp?stamp:Now();f.incomplete=m->frameEpoch!=m->epoch.load();
    std::lock_guard<std::mutex> lock(m->registration); // consumer only; producers never take this to record
    for(auto& l:m->lanes){auto read=l.read.load(std::memory_order_relaxed),write=l.write.load(std::memory_order_acquire);bool seen=false;
        while(read!=write){auto e=l.events[read%l.events.size()];++read;seen=true;if(!Active())continue;
            if(e.kind==0){if(f.scopes.size()==ProfileLimits::FrameEvents){++m->truncated;continue;}f.scopes.push_back({e.node,e.parent,e.depth,e.thread,e.frame,e.start,e.end,e.exclusive,e.wait,m->labels[m->nodes[e.node].label].data()});}
            else if(f.boundaries.size()<64)f.boundaries.push_back(m->labels[e.node].data());else ++m->truncated;
        }l.read.store(read,std::memory_order_release);
        {
            std::lock_guard<std::mutex> counters(l.counterMutex);
            if(Active()&&l.counterEpoch==m->epoch.load())for(unsigned n=0;n<l.pendingCount;++n){
                seen=true;auto label=l.pending[n];const auto& c=l.counters[label];auto name=m->labels[label].data();
                auto i=std::find_if(f.counters.begin(),f.counters.end(),[&](const auto& v){return v.name==name;});
                if(i==f.counters.end()){
                    if(f.counters.size()==ProfileLimits::Counters){++m->truncated;continue;}
                    const auto mode=ProfileCounterMode(c.mode);
                    f.counters.push_back({name,mode==ProfileCounterMode::Sum?c.sum:mode==ProfileCounterMode::Maximum?c.maximum:c.latest,c.observed,mode});
                }else if(i->mode==ProfileCounterMode::Sum)i->value+=c.sum;
                else if(i->mode==ProfileCounterMode::Maximum)i->value=std::max(i->value,c.maximum);
                else if(c.observed>=i->observed){i->value=c.latest;i->observed=c.observed;}
            }
            m->DiscardCounters(l);
        }
        if(seen)f.threads.push_back({l.id,l.name});
    }
    if(!Active())return;
    std::vector<std::pair<std::uint64_t,std::uint64_t>> covered,waits;
    for(auto& s:f.scopes)if(s.thread==f.mainThread){auto a=std::max(f.start,s.start),b=std::min(f.end,s.end);if(b>a){if(!s.parent)covered.push_back({a,b});if(s.wait)waits.push_back({a,b});}}
    f.coverage=coverage(std::move(covered));f.waiting=coverage(std::move(waits));f.unattributed=(f.end-f.start)>f.coverage?f.end-f.start-f.coverage:0;f.gpuAvailable=m->gpuAvailable;f.gpuStatus=m->gpuStatus;f.diagnostics=Diagnostics();
    if(!m->lastMemory||f.end-m->lastMemory>=1'000'000'000ull){
#ifdef _WIN32
PROCESS_MEMORY_COUNTERS_EX memory{}; memory.cb=sizeof(memory);
if(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory))){m->virtualBytes=memory.PrivateUsage;m->rss=memory.WorkingSetSize;}
#else
std::ifstream in("/proc/self/statm");std::uint64_t pages=0,resident=0;if(in>>pages>>resident){auto size=std::uint64_t(sysconf(_SC_PAGESIZE));m->virtualBytes=pages*size;m->rss=resident*size;}
#endif
m->lastMemory=f.end;}
    f.processResidentBytes=m->rss;f.processVirtualBytes=m->virtualBytes;f.profilerReservedBytes=ReservedBytes();
    if(f.startup)m->startup=f;
    if(f.end-f.start>=m->spikeThreshold){m->spikes[m->spikeNext]=f;m->spikeNext=(m->spikeNext+1)%ProfileLimits::Spikes;m->spikeSize=std::min(m->spikeSize+1,ProfileLimits::Spikes);}
    std::swap(m->history[m->historyNext],m->current);m->historyNext=(m->historyNext+1)%ProfileLimits::Frames;m->historySize=std::min(m->historySize+1,ProfileLimits::Frames);
    auto& saved=m->history[(m->historyNext+ProfileLimits::Frames-1)%ProfileLimits::Frames];saved.collectionNanoseconds=Now()-collectionStart;
    if(m->startup.id==saved.id)m->startup.collectionNanoseconds=saved.collectionNanoseconds;
    for(auto& spike:m->spikes)if(spike.id==saved.id)spike.collectionNanoseconds=saved.collectionNanoseconds;
    Recorder().Observe(*this,saved);
}
void PerformanceProfiler::Clear(){Recorder().Reset();++m->epoch;m->historySize=m->historyNext=m->spikeSize=m->spikeNext=0;m->startup={};m->previousStart=0;m->current.fixed.clear();m->current.gpu.clear();
    for(auto& l:m->lanes)l.read.store(l.write.load(std::memory_order_acquire),std::memory_order_release);
}
std::vector<ProfileFrameSnapshot> PerformanceProfiler::History()const{std::vector<ProfileFrameSnapshot> out;for(unsigned i=0;i<m->historySize;++i)out.push_back(m->history[(m->historyNext+ProfileLimits::Frames-m->historySize+i)%ProfileLimits::Frames]);return out;}
std::vector<ProfileFrameSnapshot> PerformanceProfiler::Spikes()const{std::vector<ProfileFrameSnapshot> out;for(unsigned i=0;i<m->spikeSize;++i)out.push_back(m->spikes[(m->spikeNext+ProfileLimits::Spikes-m->spikeSize+i)%ProfileLimits::Spikes]);return out;}
ProfileFrameSnapshot PerformanceProfiler::Startup()const{return m->startup;}
std::vector<ProfileFrameIndex> PerformanceProfiler::Timeline()const{
    std::vector<ProfileFrameIndex> out;out.reserve(m->historySize);
    for(unsigned i=0;i<m->historySize;++i){const auto& f=m->history[(m->historyNext+ProfileLimits::Frames-m->historySize+i)%ProfileLimits::Frames];out.push_back({f.id,double(f.end-f.start)/1e6,unsigned(f.fixed.size()),f.startup});}return out;
}
ProfileFrameSnapshot PerformanceProfiler::Snapshot(std::uint64_t id)const{
    if(m->startup.id==id)return m->startup;
    for(unsigned i=0;i<m->historySize;++i){const auto& f=m->history[(m->historyNext+ProfileLimits::Frames-m->historySize+i)%ProfileLimits::Frames];if(f.id==id)return f;}
    for(unsigned i=0;i<m->spikeSize;++i){const auto& f=m->spikes[(m->spikeNext+ProfileLimits::Spikes-m->spikeSize+i)%ProfileLimits::Spikes];if(f.id==id)return f;}return {};
}
ProfileNodeSummary PerformanceProfiler::NodeSummary(std::uint32_t node,std::uint64_t thread)const{
    ProfileNodeSummary result;result.frames=m->historySize;double ns=0;
    for(unsigned i=0;i<m->historySize;++i){const auto& f=m->history[(m->historyNext+ProfileLimits::Frames-m->historySize+i)%ProfileLimits::Frames];for(const auto& s:f.scopes)if(s.node==node&&s.thread==thread){ns+=double(s.end-s.start);++result.calls;}}
    if(result.frames)result.perFrameMilliseconds=ns/1e6/result.frames;
    if(result.calls)result.perCallMilliseconds=ns/1e6/result.calls;
    return result;
}
ProfileSummary PerformanceProfiler::Summary()const{
    ProfileSummary result;result.frames=m->historySize;if(!result.frames)return result;
    std::array<double,ProfileLimits::Frames> v{};
    for(unsigned i=0;i<m->historySize;++i){const auto& f=m->history[(m->historyNext+ProfileLimits::Frames-m->historySize+i)%ProfileLimits::Frames];v[i]=double(f.end-f.start)/1e6;result.mean+=v[i];}
    result.latest=v[m->historySize-1];result.mean/=result.frames;std::sort(v.begin(),v.begin()+m->historySize);auto n=m->historySize;
    result.median=n%2?v[n/2]:(v[n/2-1]+v[n/2])*.5;result.p95=v[size_t((n-1)*.95)];result.maximum=v[n-1];return result;
}
bool PerformanceProfiler::ScriptAttribution()const{return m->scripts.load();}
void PerformanceProfiler::ConfigureEnvironment(std::string_view mode){
    auto& recorder=Recorder();
    recorder.Configure();
    m->mode=mode;
    m->maxDepth=recorder.path.empty()?ProfileLimits::Depth:4;
    if(const char* depth=std::getenv("JUDAS_PROFILE_DEPTH")){char* end=nullptr;const auto value=std::strtoul(depth,&end,10);if(end&&!*end&&value>0&&value<=ProfileLimits::Depth)m->maxDepth=unsigned(value);}const char* enabled=std::getenv("JUDAS_PROFILE");recorder.depth=m->maxDepth;Enable(!recorder.path.empty()||(enabled&&std::strcmp(enabled,"0")));Freeze(false);const char* scripts=std::getenv("JUDAS_PROFILE_SCRIPTS");m->scripts=scripts?std::strcmp(scripts,"0")!=0:recorder.path.empty();if(auto spike=std::getenv("JUDAS_PROFILE_SPIKE_MS")){double ms=std::strtod(spike,nullptr);if(std::isfinite(ms)&&ms>0)m->spikeThreshold=std::uint64_t(ms*1e6);}}
ProfileScope::ProfileScope(ProfileLabel& l,bool wait,std::uint64_t stamp){auto& p=PerformanceProfiler::Get();if(p.Active())token=p.Begin(p.Label(l),wait,stamp);}
ProfileScope::ProfileScope(std::uint32_t l,bool wait,std::uint64_t stamp){token=PerformanceProfiler::Get().Begin(l,wait,stamp);}
void ProfileScope::End(std::uint64_t stamp){if(token.sequence){PerformanceProfiler::Get().End(token,stamp);token={};}}
namespace {ProfileLabel fixedLabel("Fixed simulation step");}
ProfileFixedStep::ProfileFixedStep(double seconds):debugWaitStart(PhysicsDebugClock::Excluded()),dt(seconds),scope(fixedLabel){if(PerformanceProfiler::Get().Active())start=PerformanceProfiler::Now();}
ProfileFixedStep::~ProfileFixedStep(){if(start)PerformanceProfiler::Get().FixedStep(start,PerformanceProfiler::Now(),dt,PhysicsDebugClock::Excluded()-debugWaitStart);}
ProfileRun::~ProfileRun(){
    auto& profiler=PerformanceProfiler::Get();
    Recorder().Save(profiler,profiler.FrameId());
    Recorder().Join();
    if(const char* path=std::getenv("JUDAS_PROFILE_OUTPUT")){std::string error;if(!PerformanceProfiler::Get().Export(path,error))std::fprintf(stderr,"Profiler report: %s\n",error.c_str());}}
bool PerformanceProfiler::Export(const std::string& path,std::string& error)const{
    return WriteProfile(path,error,Enabled(),Frozen(),m->maxDepth,Diagnostics(),m->startup,History(),Spikes(),nullptr);
}
namespace {
bool WriteProfile(const std::string& path,std::string& error,bool enabled,bool frozen,unsigned depth,
                  const ProfileDiagnostics& stats,const ProfileFrameSnapshot& startup,
                  const std::vector<ProfileFrameSnapshot>& frames,
                  const std::vector<ProfileFrameSnapshot>& spikes,const HitchInfo* hitch){
    std::ofstream out(path);if(!out){error="cannot write profiler snapshot: "+path;return false;}
    out<<std::setprecision(17);
    auto diagnostics=[&](const ProfileDiagnostics& d){out<<"{\"dropped_events\":"<<d.droppedEvents<<",\"exhausted_labels\":"<<d.exhaustedLabels<<",\"exhausted_nodes\":"<<d.exhaustedNodes<<",\"exhausted_threads\":"<<d.exhaustedThreads<<",\"incomplete_scopes\":"<<d.incompleteScopes<<",\"open_scopes\":"<<d.openScopes<<",\"truncated_records\":"<<d.truncatedFrames<<",\"gpu_dropped\":"<<d.gpuDropped<<",\"nested_frames\":"<<d.nestedFrames<<'}';};
    auto frame=[&](const ProfileFrameSnapshot& f){out<<"{\"id\":"<<f.id<<",\"world_boundary_id\":"<<f.world<<",\"mode\":"<<quote(f.mode)<<",\"startup\":"<<(f.startup?"true":"false")<<",\"capture_boundary\":"<<(f.incomplete?"true":"false")<<",\"start_ns\":"<<f.start<<",\"end_ns\":"<<f.end<<",\"interval_ns\":"<<f.interval<<",\"collection_ns\":"<<f.collectionNanoseconds<<",\"main_thread\":"<<f.mainThread<<",\"covered_ns\":"<<f.coverage<<",\"waiting_ns\":"<<f.waiting<<",\"unattributed_ns\":"<<f.unattributed<<",\"fixed\":{\"accumulator_seconds\":"<<f.accumulatorSeconds<<",\"discarded_seconds\":"<<f.discardedSeconds<<",\"cap_reached\":"<<(f.capReached?"true":"false")<<",\"paused\":"<<(f.paused?"true":"false")<<",\"steps\":[";
        bool comma=false;for(auto& s:f.fixed){if(comma)out<<',';comma=true;out<<"{\"id\":"<<s.id<<",\"start_ns\":"<<s.start<<",\"end_ns\":"<<s.end<<",\"simulation_seconds\":"<<s.simulationSeconds<<",\"debugger_wait_ns\":"<<s.debuggerWaitNanoseconds<<'}';}out<<"]},\"threads\":[";comma=false;for(auto& t:f.threads){if(comma)out<<',';comma=true;out<<"{\"id\":"<<t.id<<",\"name\":"<<quote(t.name)<<'}';}out<<"],\"scopes\":[";comma=false;
        for(auto& s:f.scopes){if(comma)out<<',';comma=true;out<<"{\"node\":"<<s.node<<",\"parent\":"<<s.parent<<",\"depth\":"<<s.depth<<",\"thread\":"<<s.thread<<",\"origin_frame\":"<<s.originFrame<<",\"name\":"<<quote(s.name)<<",\"start_ns\":"<<s.start<<",\"end_ns\":"<<s.end<<",\"inclusive_ns\":"<<(s.end-s.start)<<",\"exclusive_ns\":"<<s.exclusive<<",\"wait\":"<<(s.wait?"true":"false")<<'}';}
        out<<"],\"counters\":[";comma=false;for(auto& c:f.counters){if(comma)out<<',';comma=true;out<<"{\"name\":"<<quote(c.name)<<",\"value\":"<<c.value<<",\"mode\":"<<quote(c.mode==ProfileCounterMode::Sum?"frame_sum":c.mode==ProfileCounterMode::Maximum?"frame_max":"frame_latest_observation")<<'}';}
        out<<"],\"gpu\":{\"available\":"<<(f.gpuAvailable?"true":"false")<<",\"status\":"<<quote(f.gpuStatus)<<",\"passes\":[";comma=false;for(auto& g:f.gpu){if(comma)out<<',';comma=true;out<<"{\"token\":"<<g.token<<",\"source_frame\":"<<g.frame<<",\"camera\":"<<g.camera<<",\"pass\":"<<quote(g.pass)<<",\"pending\":"<<(g.pending?"true":"false")<<",\"milliseconds\":";if(g.pending)out<<"null";else out<<g.milliseconds;out<<",\"submitted_cpu_ns\":"<<g.submitted<<",\"gpu_start_ns\":"<<g.gpuStart<<",\"gpu_end_ns\":"<<g.gpuEnd;out<<'}';}
        out<<"]},\"memory\":{\"profiler_reserved_estimate_bytes\":"<<f.profilerReservedBytes<<",\"linux_resident_bytes\":"<<f.processResidentBytes<<",\"linux_virtual_bytes\":"<<f.processVirtualBytes<<"},\"boundaries\":[";comma=false;for(auto& b:f.boundaries){if(comma)out<<',';comma=true;out<<quote(b);}out<<"],\"diagnostics\":";diagnostics(f.diagnostics);out<<'}';};
    out<<'{';
    if(hitch)out<<"\"hitch\":{\"frame\":"<<hitch->frame<<",\"interval_ns\":"<<hitch->interval
                <<",\"budget_ns\":"<<hitch->budget<<"},";
    out<<"\"schema\":1,\"clock\":\"steady monotonic nanoseconds\",\"scope_units\":\"elapsed ns on named thread; workers and nested scopes overlap\",\"gpu_units\":\"ms from delayed GL timestamps, inclusive pass intervals\",\"capture_enabled\":"<<(enabled?"true":"false")<<",\"frozen\":"<<(frozen?"true":"false")<<",\"waits_included_in_outer_work\":true,\"limits\":{\"threads\":"<<ProfileLimits::Threads<<",\"labels\":"<<ProfileLimits::Labels<<",\"nodes\":"<<ProfileLimits::Nodes<<",\"events_per_lane\":"<<ProfileLimits::LaneEvents<<",\"events_per_frame\":"<<ProfileLimits::FrameEvents<<",\"history_frames\":"<<ProfileLimits::Frames<<",\"recorded_scope_depth\":"<<depth<<",\"spikes\":"<<ProfileLimits::Spikes<<"},\"diagnostics\":";diagnostics(stats);out<<",\"startup\":";if(startup.id)frame(startup);else out<<"null";
    out<<",\"frames\":[";bool comma=false;for(auto& f:frames){if(comma)out<<',';comma=true;frame(f);}out<<"],\"spikes\":[";comma=false;for(auto& f:spikes){if(comma)out<<',';comma=true;frame(f);}out<<"]}\n";
    out.close();
    if(!out){error="failed writing profiler snapshot: "+path;return false;}error.clear();return true;
}
}
