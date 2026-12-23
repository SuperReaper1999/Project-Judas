#pragma once
#include "EditorAction.h"
struct EditorPanelState;

class EditorCommandPalette {
  public:
    bool Begin(EditorPanelState &, bool captured);
    // Completes an open palette. The caller resolves the chosen stable ID this frame.
    std::string Choose(const std::vector<EditorAction> &);

  private:
    char query[160]{};
    int selected = 0;
};
