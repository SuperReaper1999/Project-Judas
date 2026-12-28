#include "EditorApplication.h"
#include "EditorBakeJob.h"
#include "BuildIdentity.h"


int main(int argc, char** argv) {
    if (HandleBuildIdentityArguments(argc, argv, "editor")) return 0;
    if (argc==2 && std::string(argv[1])=="--internal-navigation-worker") return RunEditorBakeWorker();
    EditorApplication editor;
    return editor.Run(argc, argv);
}
