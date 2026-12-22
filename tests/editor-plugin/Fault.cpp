#include "JudasEditorPlugin.h"
#include <cstdlib>

namespace {
void *Create() {
    return std::getenv("FAIL_CREATE") ? nullptr : new int(0);
}
int Draw(void *, const JudasPanelUI *) {
    throw 1;
}
void Destroy(void *p) {
    delete static_cast<int *>(p);
    setenv("PLUGIN_DESTROYED", "1", 1);
}
}

extern "C" const JudasEditorPlugin *judas_editor_plugin() {
    static const JudasEditorPlugin bad{99, sizeof(JudasEditorPlugin), "Bad", Create, Draw, Destroy};
    static const JudasEditorPlugin good{1, sizeof(JudasEditorPlugin), "Fault", Create, Draw, Destroy};
    return std::getenv("BAD_ABI") ? &bad : &good;
}
