#include "scripting/compiled/Values.h"

#include <iostream>

using namespace JudasCompiled;

int main() {
    const auto &modules = projectModules();
    if (modules.size() != 1) {
        std::cerr << "Expected exactly one compiled smoke module\n";
        return 1;
    }
    const auto &module = modules.front();
    Context c;
    try {
        c.begin();
        auto ns = c.make();
        ns.ptr->prototype = {};
        auto body = c.invoke(c.function(module.link, {}), ns, {});
        ns.ptr->frozen = true;
        c.modules.emplace(module.path, ns);
        c.invoke(body, {}, {});

        auto result = c.invoke(c.get({ns, Value("run")}), {}, {});
        c.drainJobs();
        const auto json = c.globalValue("JSON");
        const auto actual = c.invoke(c.get({json, Value("stringify")}), json, {result});
        if (actual.type != Tag::String || actual.text() != "[17,\"\xc3\xa9\",true,15,true,true]") {
            std::cerr << "Unexpected JudasJS result: " << c.textOf(actual) << '\n';
            return 1;
        }
        std::cout << "Android native JudasJS smoke: " << actual.text() << '\n';
        return 0;
    } catch (const Fault &fault) {
        std::cerr << "Unexpected JudasJS fault: " << c.textOf(c.caught(fault)) << '\n';
        return 1;
    } catch (const std::exception &error) {
        std::cerr << "JudasJS smoke failed: " << error.what() << '\n';
        return 1;
    }
}
