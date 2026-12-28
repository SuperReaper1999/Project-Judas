#include "ScriptTools.h"
#include "scripting/compiled/ModuleHost.h"
#include "AssetDatabase.h"
#include "SceneFingerprint.h"
#include "EngineHost.h"
#include "RuntimeWorld.h"
#include "NetworkSession.h"
#include "PlatformServices.h"
#include <filesystem>
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl2.h"
#include "glad/gl.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>

namespace {
std::string Read(const std::string& path){
    std::ifstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Cannot read script source.");
    std::string result;char block[4096];
    while(f.read(block,sizeof(block))||f.gcount()){
        result.append(block,size_t(f.gcount()));if(result.size()>1024*1024)throw std::runtime_error("Source exceeds the 1 MiB script limit.");
    }
    if(f.bad())throw std::runtime_error("Script source read failed.");
    return result;
}
}
void ScriptTools::Open(const std::string& path,const AssetDatabase& assets){
    const auto* record=assets.FindByRelativePath(path);if(!record||record->type!=AssetType::Script)return;
    if(path==file&&record->path==sourcePath)return;
    if(editing){status="Finish or discard the current source edit before opening another file.";return;}
    std::string bytes;try{bytes=Read(record->path);}catch(const std::exception& e){status=e.what();return;}
    checkedAsset.clear();checkedMeta.clear();
    file=path;sourcePath=record->path;loadedBytes=std::move(bytes);scrollToLine=true;
    if(loadedBytes.size()>1024*1024){status="Source exceeds the 1 MiB script limit";loadedBytes.clear();return;}
    edit.assign(1024*1024+1,0);std::copy(loadedBytes.begin(),loadedBytes.end(),edit.begin());
}
void ScriptTools::OpenDiagnostic(const ScriptDiagnostic& diagnostic,const AssetDatabase& assets){
    const AssetRecord* selected=assets.Find(diagnostic.asset);size_t earliest=std::string::npos;int line=1;
    for(const auto& [id,record]:assets.Records())if(record.type==AssetType::Script){
        (void)id;const auto marker=record.relativePath+":";size_t offset=diagnostic.message.find(marker);
        while(offset!=std::string::npos){
            const auto at=offset+marker.size();
            if(at<diagnostic.message.size()&&std::isdigit(static_cast<unsigned char>(diagnostic.message[at]))&&offset<earliest){
                try{const auto value=std::stoi(diagnostic.message.substr(at));if(value>0){selected=&record;earliest=offset;line=value;}}catch(...){}
            }
            offset=diagnostic.message.find(marker,offset+marker.size());
        }
    }
    if(selected){Open(selected->relativePath,assets);requestedLine=line;scrollToLine=true;}
}
bool ScriptTools::OpenForEditing(const std::string& path,const AssetDatabase& assets){
    visible=true;
    Open(path,assets);
    if(file!=path||sourcePath.empty())return false;
    const auto* record=assets.FindByRelativePath(path);
    if(!record||record->missing||record->readOnly){status="Source is missing or read-only.";return false;}
    editing=true;return true;
}
void ScriptTools::Attach(RuntimeWorld& world,EngineHost& host){
    if(!enabled){if(world.Scripts())world.Scripts()->SetDebugger({});return;}
    auto& scripts=world.PrepareScriptTools();
    scripts.SetDebugger([this, &host, &scripts, &world](const ScriptDebugStop& stop) {
        const auto* network = world.NetworkIfLoaded();
        const auto action = Pause(stop, host, network && network->Active());
        scripts.SetBreakpoints(points);
        return action;
    }, breakOnException);
    scripts.SetBreakpoints(points);
    if(pendingBreak){scripts.BreakOnNextInstruction();pendingBreak=false;}
}
bool ScriptTools::ApplyReload(RuntimeWorld& world,bool fullWorld){
    const bool pending=world.Scripts() && world.Scripts()->ReloadPending();
    if(!reloadRequested&&!pending)return false;
    reloadRequested=false;
    if(!pending&&editing){status="Save or discard source edits before reload.";return true;}
    auto& scripts=world.PrepareScriptTools();
    std::string detail;
    const auto result=scripts.ReloadStep(preserve,detail);
    if(result==ScriptReloadStatus::Pending){status=detail;return false;}
    clockReset=true;
    if(result==ScriptReloadStatus::Failed){status="Reload rejected: "+detail;return true;}
    status=detail.empty()?"":detail+" | ";
    projectDiagnostics.clear();
    restoreWarnings.clear();
    if(fullWorld && JudasCompiled::ModuleHost::active)
        restoreWarnings=JudasCompiled::ModuleHost::active->restoreWarnings;
    if(!restoreWarnings.empty())status+="Review full-world save warnings in Scripting. ";
    status+="Reloaded at callback boundary. Constructors and start run again. Stop and Play before saving.";
    return true;
}
bool ScriptTools::SaveSourceEdits(const AssetDatabase& assets){
    const auto* record=assets.FindByRelativePath(file);
    if(!record||record->readOnly||record->type!=AssetType::Script){status="Source is missing or read-only.";return false;}
    if(record->path!=sourcePath){status="Project/source changed; read the intended file before saving.";return false;}
    if(edit.empty()||edit.back()!=0){status="Source buffer is not terminated.";return false;}
    std::string staged;
    try{
        if(Read(record->path)!=loadedBytes)throw std::runtime_error("Disk changed externally. Copy your edit, then read from disk; refusing to overwrite.");
        const std::string bytes=edit.data();if(bytes.size()>1024*1024)throw std::runtime_error("Source exceeds 1 MiB.");
        staged=CreateImportStagingFile(record->path);
        {std::ofstream out(staged,std::ios::binary|std::ios::trunc);out.write(bytes.data(),std::streamsize(bytes.size()));out.close();if(!out)throw std::runtime_error("Source staging write failed.");}
        if(Read(record->path)!=loadedBytes)throw std::runtime_error("Source changed during save; refusing to overwrite.");
        if(!checkedAsset.empty()){
            std::string hash,error;
            if(record->id!=checkedAsset || std::filesystem::is_symlink(record->path) ||
               !SceneFingerprintSha256File(record->path+kAssetMetaExtension,hash,error) || hash!=checkedMeta)
                throw std::runtime_error("Script identity changed. Read from disk before saving.");
        }
        std::filesystem::permissions(staged,std::filesystem::status(record->path).permissions());
        ReplaceStagedFile(staged,record->path);loadedBytes=bytes;editing=false;restoreWarnings.clear();
        status="Source saved. Use Reload scripts to apply it during Play.";return true;
    }catch(const std::exception& e){if(!staged.empty()){std::error_code ec;std::filesystem::remove(staged,ec);}status=e.what();return false;}
}
void ScriptTools::Source(const AssetDatabase& assets,int activeLine,const std::string* compiled,
                         const std::string& stoppedFile){
    const auto& path=stoppedFile.empty()?file:stoppedFile;
    if(path.empty())return;
    if(!activeLine)activeLine=requestedLine;
    auto* record=assets.FindByRelativePath(path);if(!record)return;
    ImGui::TextWrapped("%s",path.c_str());
    if(stoppedFile.empty()){
    if(ImGui::Button(editing?"Discard and read disk":"Read from disk")){editing=false;file.clear();Open(record->relativePath,assets);}
    ImGui::SameLine();
    if(!record->readOnly&&ImGui::Button(editing?"Close editor":"Edit source")){
        if(editing&&!edit.empty()&&std::strcmp(edit.data(),loadedBytes.c_str())!=0)status="Save or discard source edits before closing the source editor.";
        else editing=!editing;
    }
    }
    if(enabled){
    ImGui::SameLine();ImGui::SetNextItemWidth(66);ImGui::InputInt("Line",&requestedLine,0,0);
    requestedLine=std::max(1,requestedLine);
    ImGui::SameLine();if(ImGui::Button("Toggle breakpoint")){
        auto it=std::find_if(points.begin(),points.end(),[&](const auto& p){return p.file==path&&p.line==requestedLine;});
        if(it==points.end()){if(points.size()<256)points.push_back({path,requestedLine,true});}else points.erase(it);
    }
    }
    if(editing&&stoppedFile.empty()){
        ImGui::TextWrapped("Save edits to disk, then reload scripts separately. Unsaved text never executes.");
        if(ImGui::Button("Save source"))SaveSourceEdits(assets);
        ImGui::SameLine();if(ImGui::Button("Discard edit")){editing=false;file.clear();Open(record->relativePath,assets);}
        ImGui::InputTextMultiline("##script",edit.data(),edit.size(),ImVec2(-1,250),ImGuiInputTextFlags_AllowTabInput);
    }else{
        ImGui::BeginChild("Source lines",ImVec2(0,stoppedFile.empty()?260.f:0.f),true,ImGuiWindowFlags_HorizontalScrollbar);
        std::istringstream lines(compiled?*compiled:loadedBytes);std::string text;int n=0;
        while(std::getline(lines,text)){
            ++n;bool bp=std::any_of(points.begin(),points.end(),[&](const auto& p){return p.enabled&&p.file==path&&p.line==n;});
            ImGui::PushID(n);
            const bool current=!stoppedFile.empty()&&n==activeLine;
            const auto label=std::string(bp?"* ":"  ")+(current?"> ":"  ")+std::to_string(n)+"  "+text;
            if (current) ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            const auto width=std::max(ImGui::GetContentRegionAvail().x,ImGui::CalcTextSize(label.c_str()).x);
            if(ImGui::Selectable(label.c_str(),n==activeLine,0,{width,0}))requestedLine=n;
            if (current) ImGui::PopStyleColor();
            ImGui::PopID();
            if(n==activeLine&&(scrollToLine||ImGui::IsWindowAppearing())){ImGui::SetScrollHereY(.4f);scrollToLine=false;}
        }
        ImGui::EndChild();
    }
}
void ScriptTools::Variables(const ScriptDebugVariable& v){
    if(v.children.empty())ImGui::TextWrapped("%s = %s",v.name.c_str(),v.value.c_str());
    else if(ImGui::TreeNode(&v,"%s = %s",v.name.c_str(),v.value.c_str())){for(const auto& c:v.children)Variables(c);ImGui::TreePop();}
}
void ScriptTools::CheckProject(const AssetDatabase& assets,bool fullWorld){
    restoreWarnings.clear();
    projectDiagnostics=ScriptSystem::CheckProjectSources(assets,fullWorld?&restoreWarnings:nullptr);
    if(!projectDiagnostics.empty())status="Source errors found. Open the affected file in Scripting.";
    else if(!restoreWarnings.empty())status="Scripts compile and link. Review full-world save warnings in Scripting.";
    else status="Scripts compile and link. Press Play to test gameplay.";
}
void ScriptTools::Panel(RuntimeWorld* world,const AssetDatabase& assets,bool fullWorld){
    if(!visible)return;
    ImGui::SetNextWindowSize(ImVec2(820,700),ImGuiCond_FirstUseEver);
    if(!ImGui::Begin("JudasJS developer tools",&visible)){ImGui::End();return;}
    const bool native = JudasCompiled::ModuleHost::load != nullptr;
    const bool pending=world&&world->Scripts()&&world->Scripts()->ReloadPending();
    ImGui::TextWrapped("%s", native
        ? "Native Play compiles saved scripts. Reload builds changed modules while the current game runs."
        : "Edit source, Save source, then Play. During Play, save and Reload scripts deliberately.");
    ImGui::SetNextItemWidth(-1);
    if(ImGui::BeginCombo("Project script",file.empty()?"Choose source":file.c_str())){
        for(const auto& [id,a]:assets.Records())if(a.type==AssetType::Script){(void)id;if(ImGui::Selectable(a.relativePath.c_str(),file==a.relativePath))Open(a.relativePath,assets);}
        ImGui::EndCombo();
    }
    Source(assets);
    if(ImGui::Button("Check project scripts"))CheckProject(assets,fullWorld);
    ImGui::SameLine();ImGui::BeginDisabled(!world || pending || editing);
    if(ImGui::Button("Reload scripts"))reloadRequested=true;
    ImGui::EndDisabled();
    for(const auto& d:projectDiagnostics){ImGui::PushID(&d);if(ImGui::SmallButton("Open source"))OpenDiagnostic(d,assets);ImGui::SameLine();ImGui::TextWrapped("%s",d.message.c_str());ImGui::PopID();}
    if(fullWorld && !restoreWarnings.empty() &&
       ImGui::CollapsingHeader("Full-world save warnings",ImGuiTreeNodeFlags_DefaultOpen)){
        for(const auto& warning:restoreWarnings){
            ImGui::PushID(&warning);
            if(warning.find(": warning [restore]")!=std::string::npos){
                if(ImGui::SmallButton("Open source"))OpenDiagnostic({0,0,{},"restore",warning},assets);
                ImGui::SameLine();
            }
            ImGui::TextWrapped("%s",warning.c_str());
            ImGui::PopID();
        }
    }
    if(world){
        auto& scripts=world->PrepareScriptTools();
        if(!scripts.Diagnostics().empty()&&ImGui::CollapsingHeader("Runtime errors",ImGuiTreeNodeFlags_DefaultOpen)){
            for(const auto& d:scripts.Diagnostics()){
                ImGui::PushID(&d);if(ImGui::SmallButton("Open"))OpenDiagnostic(d,assets);ImGui::SameLine();
                ImGui::TextWrapped("Entity %llu / slot %llu / %s\n%s",(unsigned long long)d.entity,(unsigned long long)d.slot,d.callback.c_str(),d.message.c_str());ImGui::PopID();
            }
        }
        if(ImGui::CollapsingHeader("Console (latest 256)"))for(const auto& text:scripts.ConsoleMessages())ImGui::TextWrapped("%s",text.c_str());
    }
    if(ImGui::CollapsingHeader("Debugger and reload options",enabled?ImGuiTreeNodeFlags_DefaultOpen:ImGuiTreeNodeFlags_None)){
        ImGui::Checkbox("Attach debugger (Play)",&enabled);
        if(native)ImGui::Checkbox("Break on exceptions (including caught)",&breakOnException);
        ImGui::BeginDisabled(pending);
        ImGui::Checkbox("Keep JSON state",&preserve);
        ImGui::EndDisabled();
        if(world){
            auto& scripts=world->PrepareScriptTools();
            if(ImGui::Button("Check sources")){std::string error;status=scripts.CheckSources(error)?"Compile/link passed; constructors execute during Play.":error;}
            ImGui::SameLine();if(ImGui::Button("Break next")){enabled=true;pendingBreak=true;}
        }
        for(size_t i=0;i<points.size();++i){ImGui::PushID(int(i));ImGui::Checkbox("##enabled",&points[i].enabled);ImGui::SameLine();ImGui::Text("%s:%d",points[i].file.c_str(),points[i].line);ImGui::PopID();}
    }
    ImGui::TextWrapped("%s",status.c_str());
    ImGui::End();
}
ScriptDebugAction ScriptTools::Pause(const ScriptDebugStop& stop,EngineHost& host,bool online){
    auto& window=host.GetWindow();const bool captured=window.IsMouseCaptured();window.SetMouseCaptured(false);window.ClearPendingRequests();
    // No world update, save/load, streaming publication or recursive JS execution
    // while its C/JS call stacks are suspended. Only the tool's UI is pumped.
    GLint framebuffer=0,viewport[4];glGetIntegerv(GL_FRAMEBUFFER_BINDING,&framebuffer);glGetIntegerv(GL_VIEWPORT,viewport);
    ImGui::EndFrame();ScriptDebugAction action=ScriptDebugAction::Continue;bool done=false;selectedFrame=0;
    if(!stop.frames.empty()){Open(stop.frames.front().file,host.Assets());requestedLine=stop.frames.front().line;scrollToLine=true;}
    unsigned pauseFrame=0;
    while(!done&&!window.ShouldClose()){
        window.SetInputClaimed(true,true);window.SetHostTextInput(ImGui::GetIO().WantTextInput);window.PollEvents();
        ImGui_ImplOpenGL3_NewFrame();ImGui_ImplSDL2_NewFrame();ImGui::NewFrame();

        // A docked output pane can be shorter than a single source view.
        // Give the stopped stack its own surface without rearranging docks.
        if (drawStoppedShell) drawStoppedShell();
        const auto *area = ImGui::GetMainViewport();
        const auto pad = drawStoppedShell ? std::min(36.f, area->WorkSize.x * .03f) : 0.f;
        ImGui::SetNextWindowPos({area->WorkPos.x + pad, area->WorkPos.y + pad});
        ImGui::SetNextWindowSize({area->WorkSize.x - pad * 2, area->WorkSize.y - pad * 2});
        if (!pauseFrame) ImGui::SetNextWindowFocus();
        ImGui::Begin("JudasJS debugger  /  Paused###Judas.SourceStop", nullptr,
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking);
        ImGui::TextDisabled("World suspended   /   Entity %llu   /   Slot %llu",
                            (unsigned long long)stop.entity, (unsigned long long)stop.slot);
        if(!stop.exception.empty())ImGui::TextWrapped("Exception: %s",stop.exception.c_str());
        if(online)ImGui::TextWrapped("Online session paused at a script instruction. Transport is suspended with this world; remote peers may time out. Continue, then reconnect if needed. Ordinary gameplay pause keeps networking active.");
        auto button=[&](const char* label,ScriptDebugAction a){if(ImGui::Button(label)){action=a;done=true;}ImGui::SameLine();};
        button("Continue (F5)",ScriptDebugAction::Continue);button("Step into (F11)",ScriptDebugAction::Into);button("Step over (F10)",ScriptDebugAction::Over);button("Step out",ScriptDebugAction::Out);button("Stop Play",ScriptDebugAction::Cancel);ImGui::NewLine();
        if(!ImGui::GetIO().WantTextInput){if(ImGui::IsKeyPressed(ImGuiKey_F5)){action=ScriptDebugAction::Continue;done=true;}if(ImGui::IsKeyPressed(ImGuiKey_F10)){action=ScriptDebugAction::Over;done=true;}if(ImGui::IsKeyPressed(ImGuiKey_F11)){action=ScriptDebugAction::Into;done=true;}}
        ImGui::Separator();
        if (!stop.frames.empty() && ImGui::BeginTable("Stopped script", 2,
                ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoSavedSettings,
                {0, ImGui::GetContentRegionAvail().y})) {
            ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthStretch, .65f);
            ImGui::TableSetupColumn("Inspect", ImGuiTableColumnFlags_WidthStretch, .35f);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            const auto &active = stop.frames[selectedFrame];
            if (!active.sourceKnown)
                ImGui::TextWrapped("Source snapshot unavailable. Reload with the debugger attached.");
            else if (editing || file != active.file || active.source != loadedBytes)
                ImGui::TextWrapped("Showing the running source. Pending edits are preserved.");
            if ((active.sourceKnown || file == active.file) && host.Assets().FindByRelativePath(active.file))
                Source(host.Assets(), active.line, active.sourceKnown ? &active.source : nullptr, active.file);
            else
                ImGui::TextWrapped("Source unavailable for %s", active.file.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted("Call stack");
            const float height = std::min(ImGui::GetContentRegionAvail().y * .42f,
                ImGui::GetTextLineHeightWithSpacing() * std::max(4.f, float(stop.frames.size() + 1)));
            ImGui::BeginChild("Stack", {0, height}, true, ImGuiWindowFlags_HorizontalScrollbar);
            for (size_t i = 0; i < stop.frames.size(); ++i) {
                const auto &f = stop.frames[i];
                const auto label = f.function + "   " + f.file + ":" + std::to_string(f.line) +
                                   ":" + std::to_string(f.column);
                ImGui::PushID(int(i));
                if (ImGui::Selectable(label.c_str(), selectedFrame == int(i))) {
                    selectedFrame = int(i);
                    Open(f.file, host.Assets());
                    requestedLine = f.line;
                    scrollToLine = true;
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::TextUnformatted("Variables");
            ImGui::SameLine();
            ImGui::TextDisabled("Read-only snapshot");
            ImGui::BeginChild("Variables", {0, 0}, true);
            for (const auto &v : stop.frames[selectedFrame].variables) Variables(v);
            if (stop.frames[selectedFrame].variables.empty()) ImGui::TextDisabled("No named bindings");
            ImGui::EndChild();
            ImGui::EndTable();
        }
        if(stoppedFrame)stoppedFrame(stop,pauseFrame);
        ++pauseFrame;
        ImGui::End();ImGui::Render();
        if(presentStoppedShell) presentStoppedShell();
        else {
            glBindFramebuffer(GL_FRAMEBUFFER,0);glViewport(0,0,window.Width(),window.Height());
            glClearColor(.025f,.03f,.045f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());window.SwapBuffers();
        }
        SDL_Delay(8);
    }
    if(window.ShouldClose()){quitRequested=true;window.CancelCloseRequest();action=ScriptDebugAction::Cancel;}
    stopRequested|=action==ScriptDebugAction::Cancel;clockReset=true;
    window.ClearPendingRequests();window.Input().DiscardStickHistory();if(captured&&!stopRequested)window.SetMouseCaptured(true);
    glBindFramebuffer(GL_FRAMEBUFFER,GLuint(framebuffer));glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    ImGui_ImplOpenGL3_NewFrame();ImGui_ImplSDL2_NewFrame();ImGui::NewFrame();
    return action;
}
