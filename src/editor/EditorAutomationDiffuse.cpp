#include "EditorAutomation.h"
#include "EditorApplication.h"
#include "EditorDocument.h"
#include "SceneSerialization.h"
#include "imgui_internal.h"
#include <fstream>

// Drive the normal Scene settings widgets, including their disabled states.
// The fixture supplies the hierarchy selection. No coefficients are injected.
void EditorAutomation::RunDiffuseCheck(const std::string& prefix) {
    auto& doc=app.m_document;
    auto& ui=app.m_panels;
    auto& scene=doc.GetScene();
    auto& s=scene.Settings();
    std::string mode,error;
    std::ifstream(prefix+".diffuse")>>mode;
    auto check=[&](bool ok,const char* what){
        navigationCheck(ok,what);
        if(!ok){
            std::fprintf(stderr,"[bounce] %s %s %s\n",error.c_str(),ui.diffuseStatus.error.c_str(),
                         ui.diffuseStatus.actionError.c_str());
            app.m_quit=true;
        }
        return ok;
    };
    if(scene.Settings().name!="Two room bounce fixture"){check(false,"Two room fixture");return;}
    int t=autotestFrame-12;
    if(t==0){ui.showSceneSettings=true;return;}
    auto* window=ImGui::FindWindowByName("Scene settings");
    if(!window || !window->Active){
        if(t>3)check(false,"Scene settings open");
        return;
    }
    auto click=[&](const char* item){ImGui::ActivateItemByID(window->GetID(item));};
    const char* header="Baked colour bounce (PBR)";
    if(t<=3){
        ImGui::SetWindowPos(window,{250,30});
        ImGui::SetWindowSize(window,{610,1000});
        ImGui::SetScrollY(window,0);
        if(!window->StateStorage.GetInt(window->GetID(header)))click(header);
        return;
    }
    if(t==4 && !check(window->StateStorage.GetInt(window->GetID(header)),"Bounce controls open"))return;
    auto matched=[&]{
        return s.diffuseSetup && s.diffuseProbe && ui.diffuseStatus.error.empty() &&
               !ui.diffuseStatus.signature.empty() && ui.diffuseStatus.signature==s.diffuseSetup->lastBake;
    };
    auto save=[&]{
        Scene other;
        if(!check(doc.IsDirty() && doc.SaveAs(prefix+".saved.judas",error) && !doc.IsDirty() &&
                  LoadSceneFromFile(doc.Path(),other,error) && ScenesEqual(scene,other),
                  "Bounce save and reload"))return;
        app.m_quit=true;
    };
    if(mode=="author"){
        if(t==5)click("Set up colour bounce");
        if(t==7){
            if(!check(s.diffuseSetup && !s.diffuseProbe,"Setup alone leaves lighting off"))return;
            doc.Undo();
            if(!check(!s.diffuseSetup && !doc.IsDirty(),"Undo returns to unconfigured scene"))return;
            doc.Redo();
            doc.Select(19);
            click("Fit to selected box");
        }
        if(t==9){
            if(!check(s.diffuseSetup && s.diffuseSetup->centre==glm::vec3(-1.9f,2,-.5f) &&
                      s.diffuseSetup->halfSize==glm::vec3(1.9f,1.95f,1.5f),"Fit influence volume"))return;
            doc.Select(18);
            click("Use selected light");
        }
        if(t==11){
            if(!check(s.diffuseSetup && s.diffuseSetup->lamp==18,"Assign point light"))return;
            doc.Select(14);
            for(unsigned id:{15,16,17,20,21,22})doc.Select(id,true);
            click("Add selected boxes");
        }
        if(t==13){
            if(!check(s.diffuseSetup && s.diffuseSetup->boxes.size()==7 &&
                      ui.diffuseStatus.error.empty(),"Select seven room boxes"))return;
            click("Bake colour bounce");
        }
        if(t==15){
            if(!check(matched() && s.diffuseProbe->faces[2].r>s.diffuseProbe->faces[2].b,"Bake red"))return;
            screenshot(prefix+".panel.png");
            doc.Undo();
            if(!check(!s.diffuseProbe && s.diffuseSetup,"Undo bake keeps setup"))return;
            doc.Redo();
            save();
        }
    }else if(mode=="reopen"){
        if(t==6){
            check(matched() && !doc.IsDirty(),"Reopened bake is current");
            app.m_quit=true;
        }
    }else if(mode=="rebake"){
        if(t==6){
            if(!check(s.diffuseProbe && s.diffuseSetup && !matched() &&
                      ui.diffuseStatus.error.empty() && !ui.diffuseStatus.signature.empty() &&
                      s.diffuseProbe->faces[2].r>s.diffuseProbe->faces[2].b && !doc.IsDirty(),
                      "Changed wall marks old red bake stale without editing"))return;
            screenshot(prefix+".stale.png");
            click("Rebake colour bounce");
        }
        if(t==8){
            if(!check(matched() && s.diffuseProbe->faces[2].b>s.diffuseProbe->faces[2].r,"Rebake blue"))return;
            doc.Undo();
            if(!check(s.diffuseProbe && s.diffuseProbe->faces[2].r>s.diffuseProbe->faces[2].b &&
                      !doc.IsDirty(),"Undo rebake restores red"))return;
            doc.Redo();
            save();
        }
    }else if(mode=="invalid"){
        if(t==5){
            if(!check(matched() && scene.Find(15),"Baseline before unsupported edit"))return;
            doc.BeginEdit();
            scene.Find(15)->transform.rotation=glm::angleAxis(.2f,glm::vec3(0,1,0));
            doc.CommitEdit();
        }
        if(t==7){
            if(!check(ui.diffuseStatus.error.find("axis-aligned")!=std::string::npos,
                      "Unsupported rotated wall explained"))return;
            screenshot(prefix+".invalid.png");
            click("Rebake colour bounce");
        }
        if(t==9){
            doc.Undo();
            if(!check(!doc.IsDirty() && s.diffuseProbe && scene.Find(15)->transform.rotation.w==1,
                      "Invalid bake refused without adding history"))return;
            doc.Select(18);
            click("Add selected boxes");
        }
        if(t==11){
            check(!doc.IsDirty() && matched() && !ui.diffuseStatus.actionError.empty(),
                  "Non-box selection refused without edits");
            app.m_quit=true;
        }
    }else if(mode=="remove"){
        if(t==5)click("Remove bake");
        if(t==7){
            if(!check(!s.diffuseProbe && s.diffuseSetup,"Remove only baked result"))return;
            doc.Undo();
            if(!check(s.diffuseProbe && !doc.IsDirty(),"Undo removal"))return;
            doc.Redo();
            save();
        }
    }else check(false,"Known diffuse test action");
}
