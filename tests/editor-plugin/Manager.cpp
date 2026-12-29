// Exercise the real picker, checkboxes and trust prompt against the kit counter.
#include "editor/EditorPluginSet.h"
#include "imgui_internal.h"
#include <chrono>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace {
void Check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
    std::cout << "PASS " << message << '\n';
}

struct Fixture {
    fs::path previous = fs::current_path();
    fs::path root = fs::temp_directory_path() /
        ("judas-manager-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixture() {
        if (!fs::create_directory(root))
            throw std::runtime_error("Could not isolate bundle");
        fs::current_path(root);
    }
    ~Fixture() {
        fs::current_path(previous);
        fs::remove_all(root);
    }
    bool Loaded() const {
        auto *handle = dlopen((root / "plugin.so").c_str(), RTLD_NOW | RTLD_NOLOAD);
        if (handle)
            dlclose(handle);
        return handle != nullptr;
    }
};

ImGuiWindow *Window(const char *name) {
    auto *window = ImGui::FindWindowByName(name);
    if (!window || !window->Active)
        throw std::runtime_error(std::string("Missing window: ") + name);
    return window;
}

ImGuiWindow *Child(const char *name) {
    auto *parent = Window(name);
    for (auto *w : ImGui::GetCurrentContext()->Windows)
        if (w->Active && w->ParentWindow == parent && (w->Flags & ImGuiWindowFlags_ChildWindow))
            return w;
    throw std::runtime_error(std::string("Missing list: ") + name);
}

void Test() {
    Fixture fixture;
    EditorPluginSet set;
    set.Configure(nullptr, nullptr);
    std::string text, focus;
    auto frame = [&] {
        ImGui::NewFrame();
        ImGui::LogToBuffer();
        set.DrawManager();
        text = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
    };
    auto click = [&](ImGuiID id) {
        ImGui::ActivateItemByID(id);
        frame();
        frame();
    };
    auto button = [&](const char *window, const char *label) { click(Window(window)->GetID(label)); };
    auto choose = [&](const std::string &manifest) {
        std::ofstream("plugin.json") << manifest;
        button("Editor plugins", "Find Plugins");
        click(Child("Choose a path")->GetID("         plugin.json"));
        button("Choose a path", "Choose file");
    };
    auto toggle = [&] { click(ImHashStr("###enabled", 0, Child("Editor plugins")->GetID("counter"))); };
    set.OpenManager();
    frame();
    frame();
    Check(!set.Configured(), "no implicit discovery");
    button("Editor plugins", "Find Plugins");
    button("Choose a path", "Cancel");
    Check(!set.Configured(), "picker cancellation");
    const char *valid = R"({"schema":1,"id":"counter","version":1})";
    choose(valid);
    Check(!set.Configured() && text.find("plugin.so") != std::string::npos, "missing library");
    fs::create_symlink(COUNTER_FIXTURE, "plugin.so");
    choose(valid);
    Check(!set.Configured(), "symlink rejected");
    fs::remove("plugin.so");
    fs::copy_file(COUNTER_FIXTURE, "plugin.so");
    choose(std::string(16385, ' '));
    Check(!set.Configured() && text.find("16 KiB") != std::string::npos, "manifest size limit");
    choose(R"({"schema":1,"id":"counter","version":1,"path":"/other.so"})");
    Check(!set.Configured(), "manifest cannot redirect the loader");
    choose(R"({"schema":2,"id":"counter","version":1})");
    Check(!set.Configured(), "unsupported schema");
    choose(R"({"schema":1,"id":"counter","id":"duplicate","version":1})");
    Check(!set.Configured() && text.find("Duplicate plugin field") != std::string::npos, "duplicate key");
    choose(R"({"schema":1,"id":"counter","version":1,"requires":{"provider":1}})");
    Check(!set.Configured() && text.find("missing dependency") != std::string::npos, "provider required");
    choose(valid);
    Check(set.Configured() && !fixture.Loaded() && !set.Reveal("counter", focus), "added without loading");
    Check(text.find("ABI unchecked") != std::string::npos, "ABI not probed for preview");
    toggle();
    Check(!fixture.Loaded(), "checkbox waits for consent");
    button("Trust native plugin?", "Cancel");
    Check(!fixture.Loaded(), "cancel keeps library unloaded");
    toggle();
    std::ofstream("plugin.json") << "{}";
    button("Trust native plugin?", "Enable trusted plugin");
    Check(!fixture.Loaded(), "metadata rechecked before loading");
    std::ofstream("plugin.json") << valid;
    toggle();
    button("Trust native plugin?", "Enable trusted plugin");
    Check(fixture.Loaded() && set.Reveal("counter", focus), "explicit enable");
    button("Editor plugins", "Find Plugins");
    button("Choose a path", "Cancel");
    Check(fixture.Loaded() && set.Reveal("counter", focus), "cancel leaves active panel intact");
    choose(valid);
    Check(text.find("Duplicate plugin ID") != std::string::npos && set.Reveal("counter", focus),
          "duplicate leaves active panel intact");
    choose(R"({"schema":1,"id":"alias","version":1})");
    Check(text.find("Duplicate library") != std::string::npos && fixture.Loaded(), "duplicate path");
    std::ofstream("plugin.json") << valid;
    fs::create_directory("second");
    fs::copy_file(COUNTER_FIXTURE, "second/plugin.so");
    std::ofstream("second/plugin.json") << R"({"schema":1,"id":"second","version":1})";
    button("Editor plugins", "Find Plugins");
    click(Child("Choose a path")->GetID("[folder] second"));
    button("Choose a path", "Open folder");
    click(Child("Choose a path")->GetID("         plugin.json"));
    button("Choose a path", "Choose file");
    Check(text.find("Added second") != std::string::npos && !set.Reveal("second", focus) &&
          fixture.Loaded() && set.Reveal("counter", focus), "live addition keeps first enabled and second disabled");
    click(ImHashStr("Reload", 0, Child("Editor plugins")->GetID("counter")));
    button("Trust native plugin?", "Reload trusted plugin");
    Check(fixture.Loaded() && set.Reveal("counter", focus), "reload");
    toggle();
    Check(!fixture.Loaded() && !set.Reveal("counter", focus), "uncheck unloads");
    fs::rename("plugin.so", "original.so");
    fs::create_symlink("original.so", "plugin.so");
    toggle();
    button("Trust native plugin?", "Enable trusted plugin");
    Check(!fixture.Loaded() && text.find("non-symlink") != std::string::npos, "replaced path rejected");
    fs::remove("plugin.so");
    std::ofstream("plugin.so") << "invalid";
    toggle();
    button("Trust native plugin?", "Enable trusted plugin");
    Check(!set.Reveal("counter", focus) && text.find("Disabled") != std::string::npos, "failed load stays unchecked");
    button("Editor plugins", "Done");
    set.Configure(nullptr, nullptr);
    Check(!set.Configured(), "new session starts empty");
}
} // namespace

int main() {
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1280, 800};
    unsigned char *pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    try {
        Test();
    } catch (const std::exception &e) {
        std::cerr << "FAIL " << e.what() << '\n';
        ImGui::DestroyContext();
        return 1;
    }
    ImGui::DestroyContext();
}
