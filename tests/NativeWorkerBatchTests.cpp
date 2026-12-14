#include "worker_kernel.h"
#include "scripting/NativeScriptBatch.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <iostream>
#include <set>
#ifdef __linux__
#include <sched.h>
#endif

namespace {
using namespace JudasFixed;
using Clock = std::chrono::steady_clock;
struct Interval {
    Clock::time_point start, end;
    std::thread::id thread;
    int cpuStart, cpuEnd;
};
constexpr std::size_t count = 3072;
std::array<Interval,count> intervals{};
const auto owner = std::this_thread::get_id();

int cpu() {
#ifdef __linux__
    return sched_getcpu();
#else
    return -1;
#endif
}

double tracedKernel(unsigned& budget, std::array<IntBuffer,1> row) {
    const auto i = static_cast<std::size_t>(row[0].get(3));
    auto& call = intervals.at(i);
    call.thread = std::this_thread::get_id();
    call.cpuStart = cpu();
    call.start = Clock::now();
    double result = workerKernel(budget,row);
    call.end = Clock::now();
    call.cpuEnd = cpu();
    return result;
}

struct Overlap {
    std::set<std::thread::id> workers;
    std::chrono::nanoseconds workerTime{}, distinctCpuTime{};
};

Overlap observe() {
    std::vector<Interval> workers;
    Overlap evidence;
    for (const auto& span : intervals) {
        assert(span.end >= span.start);
        if (span.thread == owner) continue;
        workers.push_back(span);
        evidence.workers.insert(span.thread);
    }
    std::sort(workers.begin(),workers.end(),[](auto a,auto b){return a.start < b.start;});
    for (std::size_t i=0; i<workers.size(); ++i) {
        const auto& a=workers[i];
        for (std::size_t j=i+1; j<workers.size() && workers[j].start<a.end; ++j) {
            const auto& b=workers[j];
            if (a.thread==b.thread) continue;
            const auto overlap=std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::min(a.end,b.end)-b.start);
            evidence.workerTime=std::max(evidence.workerTime,overlap);
            if (a.cpuStart>=0 && b.cpuStart>=0 && a.cpuStart!=b.cpuStart &&
                    a.cpuStart==a.cpuEnd && b.cpuStart==b.cpuEnd)
                evidence.distinctCpuTime=std::max(evidence.distinctCpuTime,overlap);
        }
    }
    return evidence;
}

void fault(JobSystem& jobs, unsigned lanes, const std::vector<std::array<std::int32_t,4>>& rows) {
    try {
        (void)runWorkerKernel(jobs,lanes,rows,workerKernel);
        assert(false && "over-budget rows cannot publish results");
    } catch (const WorkerKernelFault& f) {
        assert(f.row==7);
        try {std::rethrow_if_nested(f); assert(false);}
        catch (const Retry&) {} // Original per-row cause is retained.
    }
}
}

int main() {
    using namespace JudasFixed;
    std::vector<std::array<std::int32_t,4>> snapshot;
    for (std::int32_t i=0; i<std::int32_t(count); ++i)
        snapshot.push_back({i*953%1000003,1900+i%900,37+i%73,i});
    const auto original=snapshot;
    JobSystem jobs(3);
    auto serial=runWorkerKernel(jobs,1,snapshot,tracedKernel);
    const auto single=observe();
    assert(serial.stats.ownerItems==count && !serial.stats.workerItems && !serial.stats.submitted);
    assert(single.workers.empty() && single.workerTime.count()==0);
    assert(snapshot==original);

    Overlap peak;
    for(int attempt=0; attempt<3; ++attempt) {
        auto parallel=runWorkerKernel(jobs,4,snapshot,tracedKernel);
        assert(parallel.values==serial.values);
        assert(snapshot==original);
        assert(parallel.stats.ownerItems+parallel.stats.workerItems==count);
        auto actual=observe();
        if (actual.workerTime>peak.workerTime)
            peak.workerTime=actual.workerTime;
        if (actual.distinctCpuTime>peak.distinctCpuTime)
            peak.distinctCpuTime=actual.distinctCpuTime;
        if (actual.workers.size()>peak.workers.size())
            peak.workers=std::move(actual.workers);
        std::cerr<<"owner rows="<<parallel.stats.ownerItems<<", worker rows="<<parallel.stats.workerItems<<'\n';
    }
    assert(peak.workers.size()>=2 && peak.workerTime.count()>0);
    std::cerr<<"worker threads="<<peak.workers.size()<<", longest measured worker/worker overlap="
             <<peak.workerTime.count()<<" ns; overlap with distinct sampled CPUs="
             <<peak.distinctCpuTime.count()<<" ns\n";
    auto bad=original;
    bad[7][1]=4300;
    bad[100][1]=5500;
    fault(jobs,1,bad);
    fault(jobs,4,bad);
    assert(bad[7][0]==original[7][0] && bad[100][0]==original[100][0]);
    assert(runWorkerKernel(jobs,4,std::vector<std::array<std::int32_t,4>>{},workerKernel).values.empty());
    try {
        const std::vector<std::array<std::int32_t,4>> oversized(maxWorkerKernelRows+1);
        (void)runWorkerKernel(jobs,4,oversized,workerKernel);
        assert(false && "oversized batch must be rejected");
    } catch (const std::invalid_argument&) {}
    for (double value : serial.values)
        std::cout<<static_cast<std::int32_t>(value)<<'\n';
}
