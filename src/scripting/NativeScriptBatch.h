#pragma once

#include "JobSystem.h"
#include "NativeFixed.h"

#include <exception>
#include <stdexcept>
#include <string>
#include <vector>

namespace JudasFixed {

// Prototype: an opt-in, context-free batch, not the gameplay slot scheduler.
// Only hand in a checked buffer kernel emitted by --worker-kernel. The owner
// holds the immutable input snapshot for this synchronous call. Workers get a
// stack copy of one numeric row; no runtime Context, entity or service handles.
using WorkerKernel = double (*)(unsigned&, std::array<IntBuffer,1>);
inline constexpr std::size_t maxWorkerKernelRows = 4096;
inline constexpr std::size_t maxWorkerKernelWidth = 64;
inline constexpr unsigned workerKernelStepsPerRow = 4096;

struct WorkerBatch {
    std::vector<double> values;
    JobBatchStats stats;
};

class WorkerKernelFault : public std::runtime_error {
public:
    explicit WorkerKernelFault(std::size_t row)
        : std::runtime_error("native script worker kernel failed at row " + std::to_string(row)), row(row) {}
    const std::size_t row;
};

template<std::size_t Width>
WorkerBatch runWorkerKernel(JobSystem& jobs, unsigned lanes,
        const std::vector<std::array<std::int32_t,Width>>& snapshot, WorkerKernel kernel) {
    static_assert(Width > 0 && Width <= maxWorkerKernelWidth, "unsupported worker row width");
    if (!kernel || snapshot.size() > maxWorkerKernelRows)
        throw std::invalid_argument("native script batch exceeds the prototype limits");
    WorkerBatch result{std::vector<double>(snapshot.size()),{}};
    std::vector<std::exception_ptr> faults(snapshot.size());
    result.stats = jobs.ParallelFor(snapshot.size(), 4, lanes, [&](std::size_t i) {
        auto row = snapshot[i];
        unsigned budget = workerKernelStepsPerRow;
        try {
            result.values[i] = finiteValue(kernel(budget, {{{row.data(),row.size()}}}));
        } catch (...) {
            faults[i] = std::current_exception();
        }
    }, "Independent native script kernels");

    // Commit order (including which failure takes precedence) is independent
    // of work-stealing order. Nothing leaves this function on a partial fault.
    for (std::size_t i = 0; i < faults.size(); ++i) {
        if (!faults[i]) continue;
        try { std::rethrow_exception(faults[i]); }
        catch (...) { std::throw_with_nested(WorkerKernelFault(i)); }
    }
    return result;
}

}
