#include "EditorPluginHost.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <cassert>
#include <cstdlib>
#include <dlfcn.h>
#include <iostream>

static bool Loaded(const char *path) {
    auto *handle = dlopen(path, RTLD_NOW | RTLD_NOLOAD);
    if (handle)
        dlclose(handle);
    return handle != nullptr;
}

int main(int argc, char **argv) {
    assert(argc == 3);
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.DisplaySize = ImVec2(1280, 720);
    unsigned char *pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    {
        EditorPluginHost host;
        std::string rendered;
        auto frame = [&] {
            ImGui::NewFrame();
            auto dock = ImGui::DockSpaceOverViewport();
            if (host.Enabled())
                ImGui::SetNextWindowDockID(dock, ImGuiCond_Always);
            ImGui::LogToBuffer();
            host.DrawPanel();
            rendered = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
            ImGui::Begin("Built-in control");
            ImGui::TextUnformatted("Still drawing");
            ImGui::End();
            ImGui::Render();
            auto *panel = ImGui::FindWindowByName("###judas.external.panel");
            assert(ImGui::FindWindowByName("Built-in control")->Active);
            return panel && panel->Active && panel->DockIsActive && panel->DockId == dock;
        };
        assert(!host.Configured() && !frame());
        host.Configure(argv[1]);
        assert(!host.Enabled() && !Loaded(argv[1]) && !frame());
        assert(host.Enable() && host.Enable() && Loaded(argv[1]) && frame() && frame());
        assert(rendered.find("Session count: 0") != std::string::npos);
        ImGui::ActivateItemByID(ImGui::FindWindowByName("###judas.external.panel")->GetID("Add one"));
        assert(frame() && rendered.find("Session count: 1") != std::string::npos);
        assert(host.Reload() && frame() && rendered.find("Session count: 0") != std::string::npos);
        host.Disable();
        host.Disable();
        assert(!Loaded(argv[1]) && !frame() && !host.Reload());
        host.Configure("relative.so");
        assert(!host.Enable() && !host.Error().empty());
        host.Configure(argv[2]);
        setenv("BAD_ABI", "1", 1);
        assert(!host.Enable() && !Loaded(argv[2]));
        unsetenv("BAD_ABI");
        setenv("FAIL_CREATE", "1", 1);
        assert(!host.Enable() && !Loaded(argv[2]));
        unsetenv("FAIL_CREATE");
        unsetenv("PLUGIN_DESTROYED");
        assert(host.Enable());
        frame();
        assert(!host.Enabled() && !host.Error().empty() && !Loaded(argv[2]));
        assert(std::getenv("PLUGIN_DESTROYED") && !frame());
        host.Configure(argv[1]);
        assert(host.Enable() && host.Error().empty() && frame());
    }
    assert(!Loaded(argv[1]));
    ImGui::DestroyContext();
    std::cout << "PASS editor plugin lifecycle, docking and fault recovery\n";
}
