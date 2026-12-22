#pragma once
#include "EditorContext.h"
#include "JudasEditorPlugin.h"
#include <string>

class EditorPluginHost;

class EditorPluginSelection {
  public:
    void Draw(EditorPluginHost &, EditorContext &);

  private:
    uint64_t sequence = 0;
};
