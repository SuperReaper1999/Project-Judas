// Measure the emitted arithmetic workload with debugger hooks disabled.
#include "scripting/compiled/Values.h"
#include <chrono>
#include <cstdio>

double expectedResult();

int main() {
    using namespace JudasCompiled;
    using Clock = std::chrono::steady_clock;
    Context c;
    const auto &module = projectModules().at(0);
    auto ns = c.make();
    ns.ptr->prototype = {};
    auto body = c.invoke(c.function(module.link, {}), ns, {});
    ns.ptr->frozen = true;
    c.modules.emplace(module.path, ns);
    c.invoke(body, {}, {});
    auto fn = c.get({ns, Value("run")});
    double checksum = 0;
    for (int batch = 0; batch < 10; ++batch) {
        const auto start = Clock::now();
        for (int i = 0; i < 100; ++i) {
            c.begin();
            auto result = c.invoke(fn, {}, {});
            if (result.type != Tag::Number || result.number != expectedResult()) return 1;
            checksum += result.number;
        }
        const auto elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start);
        std::printf("batch=%d us_per_call=%.3f checksum=%.9f\n", batch, elapsed.count() / 100, checksum);
    }
}
