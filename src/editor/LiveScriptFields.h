#pragma once
#include "scripting/PlayScriptInspector.h"
#include <set>

class EditorDocument;
struct EditorPanelState;

std::vector<PlayScriptSnapshot> SelectedLiveScripts(const EditorDocument &, EditorPanelState &);
void DrawLiveScriptTargets(EditorDocument &, EditorPanelState &);
void DrawLiveScriptFields(EditorDocument &, EditorPanelState &, std::vector<PlayScriptSnapshot> &);
bool CopyLiveScriptFields(EditorDocument &, RuntimeWorld &, const PlayScriptSnapshot &,
                          const std::set<std::string> &names, std::string &error);
