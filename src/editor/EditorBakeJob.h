#pragma once
#include "EditorProcessJob.h"
#include <string>
struct EditorContext;

// Private snapshot/result channel, independent of plugin and project files.
struct EditorBakeJob {
    ~EditorBakeJob();
    std::string Start(EditorContext &, unsigned kind);
    std::string Poll(bool &finished);
    std::string Apply(EditorContext &, std::string &asset);
    EditorProcessJob process;
    uint64_t owner = 0;
    unsigned kind = 0, layers = 0;
  private:
    int fd = -1;
    std::string identity, result, assets;
};
int RunEditorBakeWorker();
bool PublishEditorNavigation(const class Project &,const std::string &folder,const std::string &id,
                             const std::string &bytes,std::string &error);
