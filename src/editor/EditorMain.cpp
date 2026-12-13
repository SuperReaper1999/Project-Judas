#include "EditorApplication.h"
#include "BuildIdentity.h"

#ifdef JUDAS_NATIVE_PLAY
void EnableNativePlay();
#endif

int main(int argc, char** argv) {
    if (HandleBuildIdentityArguments(argc, argv, "editor")) return 0;
#ifdef JUDAS_NATIVE_PLAY
    EnableNativePlay();
#endif
    EditorApplication editor;
    return editor.Run(argc, argv);
}
