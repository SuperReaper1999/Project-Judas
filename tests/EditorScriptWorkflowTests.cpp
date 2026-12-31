#include "SceneFingerprint.h"
#include "render/PrimitiveDetail.h"
#include "ModelLoader.h"
#include "Tangents.h"
#include "editor/EditorScriptWorkflow.h"
#include "editor/EditorDocument.h"
#include "editor/EditorPanels.h"
#include "editor/EditorPrimitiveAssets.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "ScriptSystem.h"
#include "SceneSerialization.h"
#include "ProjectStarter.h"
#include "CollisionAsset.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <chrono>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
int main() {
    unsigned checks=0;
    auto check=[&](bool okay,const std::string& label){++checks;if(!okay)throw std::runtime_error(label);std::cout<<"PASS "<<label<<'\n';};
    try {
        const auto root=fs::temp_directory_path()/("judas-script-workflow-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        Project project;std::string error;
        check(Project::CreateNew(root.string(),"Scripts",project,error),"create ordinary project");
        AssetDatabase assets;assets.Scan(project.RootDir(),project.AssetsDir());
        EditorDocument doc;const auto owner=doc.GetScene().CreateObject("Script owner").id;doc.Select(owner);
        AssetRecord record;
        const bool created = CreateAndAttachEditorScript(doc,owner,project,assets,"MyScript",record,error);
        check(created,"create, register and attach script in one workflow: " + error);
#ifndef _WIN32
        // MSVC runners also exercise their native short temp-directory alias.
        // Unix symlinks provide an independent control for the same mechanism.
        const auto alias=root.parent_path()/(root.filename().string()+"-alias");
        fs::create_directory_symlink(root,alias);
        Project aliased;
        check(aliased.Load((alias/"Scripts.judasproj").string(),error),"open project through a directory alias");
        AssetDatabase aliasAssets;aliasAssets.Scan(aliased.RootDir(),aliased.AssetsDir());
        EditorDocument aliasDoc;auto aliasOwner=aliasDoc.GetScene().CreateObject("Alias owner").id;aliasDoc.Select(aliasOwner);
        AssetRecord aliasRecord;
        const bool aliasCreated=CreateAndAttachEditorScript(aliasDoc,aliasOwner,aliased,aliasAssets,"ViaAlias",aliasRecord,error);
        check(aliasCreated,"create and attach through a physical directory alias: "+error);
        check(aliasRecord.relativePath=="Assets/Scripts/ViaAlias.js"&&fs::is_regular_file(aliasRecord.path),"alias registration retains project-relative asset ownership");
        Project foreign;check(Project::CreateNew((root/"Foreign").string(),"Foreign",foreign,error),"create unrelated project for ownership control");
        check(!CreateAndAttachEditorScript(aliasDoc,aliasOwner,foreign,aliasAssets,"WrongProject",aliasRecord,error)&&
              !fs::exists(alias/"Assets/Scripts/WrongProject.js"),"physical ownership check still rejects a different project before writing");
        fs::remove(alias);
#endif
        check(record.type==AssetType::Script&&record.relativePath=="Assets/Scripts/MyScript.js"&&fs::is_regular_file(record.path+".judasmeta"),"ordinary project asset and metadata exist");
        check(doc.SelectedObject()->scripts.size()==1&&doc.SelectedObject()->scripts[0].asset==record.id,"selected object holds the actual script reference");
        check(ScriptSystem::CheckProjectSources(assets).empty(),"new script compiles and links through public JudasJS API");
        doc.Undo();check(doc.SelectedObject()->scripts.empty()&&fs::exists(record.path),"Undo detaches without deleting authored source");
        doc.Redo();check(doc.SelectedObject()->scripts.size()==1,"Redo restores attachment");
        check(!CreateAndAttachEditorScript(doc,owner,project,assets,"MyScript.js",record,error),"existing file is never overwritten");
        check(!CreateAndAttachEditorScript(doc,owner,project,assets,"../escape.js",record,error)&&!fs::exists(root/"escape.js"),"path traversal is rejected before writing");
        check(!CreateAndAttachEditorScript(doc,owner,project,assets,"bad.txt",record,error),"wrong source extension rejects");
        check(!AttachEditorScript(doc,owner,assets,doc.SelectedObject()->scripts[0].asset,error),"duplicate attachment is rejected");
        check(!AttachEditorScript(doc,999999,assets,record.id,error),"missing owner is rejected");
        check(!AttachEditorScript(doc,owner,assets,"missing",error),"missing asset is rejected");
        const auto second=doc.GetScene().CreateObject("Second owner").id;
        check(AttachEditorScript(doc,second,assets,doc.GetScene().Find(owner)->scripts[0].asset,error),"existing script attaches to another object without copying source");
        project.Settings().startupScene="Scenes/main.judas";
        check(SaveSceneToFile(doc.GetScene(),project.StartupScenePath(),error),"scene attachment saves normally");
        Scene scene;check(LoadSceneFromFile(project.StartupScenePath(),scene,error)&&scene.Find(owner)->scripts[0].asset==scene.Find(second)->scripts[0].asset,"reload preserves actual shared asset references");
        ResourceManager resources(nullptr,&assets);RuntimeWorld world;
        check(world.Build(scene,&resources,error),"ordinary runtime builds both attached scripts");
        InputSystem input;world.UpdateScripts(&input,.25f);
        check(world.Scripts()&&world.Scripts()->Diagnostics().empty()&&world.Scripts()->Capture().size()==2,"new scripts execute independently without VM faults");
        world.Destroy();
        EditorDocument playerDoc;
        check(PopulateVisibleProjectStarter(project,playerDoc.GetScene(),error),"ordinary unedited starter is present before player setup");
        assets.Scan(project.RootDir(),project.AssetsDir());
        const auto starterId=playerDoc.GetScene().Objects().front().id;
        auto& floor=playerDoc.GetScene().CreateObject("Ground");floor.transform.position={0,-.5f,0};floor.body=SceneBodyComponent{};floor.body->halfExtents={20,.5f,20};
        auto& gravity=playerDoc.GetScene().CreateObject("Gravity");gravity.gravity=SceneGravityComponent{};gravity.gravity->kind=SceneGravityKind::Uniform;gravity.gravity->regionRadius=100;
        const auto player=CreateEditorFirstPersonPlayer(playerDoc,project,assets,{0,0,0},0,error);
        check(player&&playerDoc.Selected()==player&&playerDoc.SelectedObject()->characterMotor&&playerDoc.SelectedObject()->scripts.size()==1,"player setup authors selected motor plus ordinary project script: "+error);
        check(!playerDoc.GetScene().Find(starterId)->scripts[0].enabled,"only exact unedited starter camera is superseded");
        playerDoc.Undo();check(!playerDoc.GetScene().Find(player)&&playerDoc.GetScene().Find(starterId)->scripts[0].enabled,"player setup and starter handoff undo together");
        playerDoc.Redo();
        assets.Scan(project.RootDir(),project.AssetsDir());
        check(ScriptSystem::CheckProjectSources(assets).empty(),"generated player uses documented public APIs");
        check(world.Build(playerDoc.GetScene(),&resources,error),"generated player builds through normal runtime");
        input.SetMap(project.Settings().input,error);
        for(int i=0;i<120;++i){input.BeginFrame();input.BeginFixedStep();world.FixedScripts(&input,1.f/60);world.Physics().Step(1.f/60);world.UpdateCharacters(1.f/60);world.UpdateScripts(&input,1.f/60);}
        auto* motor=world.RuntimeCharacter(player);check(motor&&motor->result.supported,"real player motor settles on authored ground");
        const auto start=motor->position;input.SetPhysical("key:W",1);
        for(int i=0;i<60;++i){input.BeginFixedStep();world.FixedScripts(&input,1.f/60);world.Physics().Step(1.f/60);world.UpdateCharacters(1.f/60);world.UpdateScripts(&input,1.f/60);input.BeginFrame();}
        check(motor->position.z<start.z-2&&std::abs(motor->position.y-start.y)<.05f,"logical WASD drives actual collision-aware motor displacement");
        input.SetPhysical("key:W",0);input.SetPhysical("key:Space",1);input.BeginFixedStep();world.FixedScripts(&input,1.f/60);world.Physics().Step(1.f/60);world.UpdateCharacters(1.f/60);
        check(motor->velocity.y>3,"logical jump applies actual motor velocity");
        world.PresentationScripts(&input,1.f/60,.5f);check(world.view.has_value()&&world.pointerCapture,"player publishes a presentation camera and capture request");
        const auto firstView=world.view->pose.position;const auto savedVelocity=motor->velocity;
        input.BeginFrame();input.SetPhysical("key:V",1);world.UpdateUIScripts(&input,1.f/60);world.PresentationScripts(&input,1.f/60,.5f);
        check(glm::length(world.view->pose.position-firstView)>3&&world.RuntimeCharacter(player)==motor&&motor->velocity==savedVelocity,"V switches to third person without replacing player or changing physics state");
        check(world.RuntimeDefinition(player)->renderVisible,"third-person view shows the authored capsule body");
        const auto obstruction=world.Physics().CreateStaticBox(firstView+glm::vec3(0,0,2),{1,1,.1f},.6f,0);
        world.PresentationScripts(&input,1.f/60,.5f);
        check(glm::length(world.view->pose.position-firstView)>.5f&&glm::length(world.view->pose.position-firstView)<2,
              "third-person camera sphere-cast pulls in before a real physical wall");
        world.Physics().DestroyBody(obstruction);
        input.BeginFrame();input.SetPhysical("key:V",0);world.UpdateUIScripts(&input,1.f/60);input.BeginFrame();input.SetPhysical("key:V",1);world.UpdateUIScripts(&input,1.f/60);world.PresentationScripts(&input,1.f/60,.5f);
        check(glm::length(world.view->pose.position-firstView)<.001f&&!world.RuntimeDefinition(player)->renderVisible,"switching back restores first-person camera and hides own mesh");
        check(world.Scripts()->Diagnostics().empty(),"player lifecycle and public calls remain fault-free");
        world.EndScripts();check(!world.view&&!world.pointerCapture,"Stop releases player camera and capture");world.Destroy();
        EditorDocument thirdDoc;const auto thirdPlayer=CreateEditorFirstPersonPlayer(thirdDoc,project,assets,{},0,error,true);
        check(thirdPlayer&&thirdDoc.SelectedObject()->scripts[0].properties=="{\"thirdPerson\":true}","third-person preset authors the same player with a view property");
        thirdDoc.Undo();check(!thirdDoc.GetScene().Find(thirdPlayer),"third-person player creation remains one Undo transaction");
        namespace detail=JudasRender::PrimitiveDetail;
        auto verifyMesh=[&](const MeshData& m,bool winding){
            auto stream=m.indices;
            stream.insert(stream.end(),m.lodIndices.begin(),m.lodIndices.end());
            size_t previous=stream.size()+1;
            for(const auto& level:m.lods) {
                bool valid=level.count>0 && level.count%3==0 && level.count<previous;
                for(unsigned i=level.first;i<level.first+level.count;i+=3) {
                    const auto& a=m.vertices.at(stream.at(i));
                    const auto& b=m.vertices.at(stream.at(i+1));
                    const auto& c=m.vertices.at(stream.at(i+2));
                    auto n=glm::cross(b.position-a.position,c.position-a.position);
                    valid&=glm::length(n)>1e-7f && (!winding||glm::dot(n,a.normal+b.normal+c.normal)>0);
                }
                check(valid,"indexed detail has valid outward, non-degenerate triangles");
                previous=level.count;
            }
        };
        {
            EditorDocument parts;
            auto& o=parts.GetScene().CreateObject("Axial assembly");
            const auto id=o.id;
            auto& b=o.body.emplace();
            b.shape=SceneShape::Compound;
            b.motion=SceneBodyMotion::Dynamic;
            b.compoundBoxes={CompoundBox{{0,0,0},{.2f,.5f,.2f}},CompoundBox{{1,0,0},{.1f,.25f,.1f}}};
            b.compoundBoxes[0].type=ShapeType::Cylinder;
            b.compoundBoxes[0].radius=.2f;
            parts.BeginEdit();
            b.compoundBoxes[1].type=ShapeType::Capsule;
            b.compoundBoxes[1].radius=.1f;
            b.compoundBoxes[1].key=23;
            b.compoundBoxes[1].rotation={.5f,.5f,.5f,.5f};
            parts.CommitEdit();
            parts.Undo();
            check(parts.GetScene().Find(id)->body->compoundBoxes[1].type==ShapeType::Box,
                  "undo restores original child with unchanged extents");
            parts.Redo();
            Scene reopened;
            const auto path=(root/"assembly.judas").string();
            std::string before,after;
            check(ComputeSceneFingerprint(parts.GetScene(),before,error)&&
                  SaveSceneToFile(parts.GetScene(),path,error)&&LoadSceneFromFile(path,reopened,error)&&
                  ComputeSceneFingerprint(reopened,after,error)&&before==after,
                  "axial compound implicit and explicit keys survive reopen");
            auto& children=reopened.Find(id)->body->compoundBoxes;
            check(children[0].key==1&&children[1].key==23&&children[1].type==ShapeType::Capsule&&
                  children[1].rotation==glm::quat(.5f,.5f,.5f,.5f),"redo retains rotated capsule");
            children[1].halfExtents.y=0;
            check(!ComputeSceneFingerprint(reopened,after,error),"invalid axial length refused");
            error.clear();
        }
        const auto cube=detail::cube();
        auto reference=cube;
        bool sharp=cube.vertices.size()==24 && cube.indices.size()==36 && GenerateMeshTangents(reference);
        for(size_t i=0;i<cube.indices.size();i+=3){
            const auto& a=cube.vertices.at(cube.indices[i]);
            const auto& b=cube.vertices.at(cube.indices[i+1]);
            const auto& c=cube.vertices.at(cube.indices[i+2]);
            sharp&=glm::cross(b.position-a.position,c.position-a.position)==a.normal &&
                   a.normal==b.normal && b.normal==c.normal && a.tangent==reference.vertices.at(i).tangent;
        }
        check(sharp,"cube retains six independent UV frames, Mikk tangents and outward triangles");
        const auto sphere=detail::sphere();
        verifyMesh(sphere,true);verifyMesh(detail::sphere(true),true);
        verifyMesh(detail::tube(true),true);verifyMesh(detail::tube(false),true);
        check(sphere.vertices.size()==425 && sphere.indices.size()==2160 &&
              sphere.vertices[200].position==sphere.vertices[224].position &&
              sphere.vertices[200].uv.x==0 && sphere.vertices[224].uv.x==1 &&
              sphere.vertices[200].tangent==sphere.vertices[224].tangent,
              "sphere shares grid vertices while retaining wrap UVs and tangent");
        const float threshold=1/sphere.lods[1].error;
        check(!detail::choose(sphere.lods,threshold*.9f,1,0)&&
              detail::choose(sphere.lods,threshold*.9f,1,1)==1&&
              !detail::choose(sphere.lods,threshold*1.01f,1,1)&&
              !detail::choose(sphere.lods,1,0,3),"hysteresis, near detail and opt-out");
        for(const auto* kind:{"capsule","cylinder"}){
            const auto primitive=CreateEditorPrimitive(playerDoc,project,assets,kind,{3,2,0},0,error);
            check(primitive!=0,"primitive creation authors selected ordinary mesh and collision");
            const auto* object=playerDoc.GetScene().Find(primitive);
            check(playerDoc.Selected()==primitive&&object->render&&object->body&&object->body->shape==(std::string(kind)=="capsule"?SceneShape::Capsule:SceneShape::Cylinder),"primitive has native collision and immediate selection");
            const auto mesh=object->render->meshAsset,shape=object->body->collisionAsset;
            check(shape.empty(),"native collision is independent of cooked assets");
            MeshData source,compact;
            auto path=fs::path(project.AssetsDir())/"Generated"/"Primitives"/(std::string(kind)+"-v1.obj");
            check(LoadObjMesh(path.string(),source,error)&&GenerateMeshTangents(source)&&
                  detail::generated(source,compact),"exact generated OBJ receives shared render-only detail");
            verifyMesh(compact,true);
            bool identical=true;
            for(size_t i=0;i<source.indices.size();++i) {
                auto& a=source.vertices[source.indices[i]];
                auto& b=compact.vertices[compact.indices[i]];
                identical&=a.position==b.position&&a.uv==b.uv;
                const bool cylinder=object->body->shape==SceneShape::Cylinder;
                auto normal=b.position;
                if(cylinder && (i<48 || i>=144))normal={0,b.position.y,0};
                else normal.y-=cylinder?b.position.y:(b.position.y<0?-.5f:.5f);
                identical&=glm::length(glm::normalize(normal)-b.normal)<1e-5f &&
                           std::abs(glm::dot(glm::vec3(b.tangent),b.normal))<1e-5f;
            }
            check(identical,"generated near positions and UVs preserved with analytic normals and perpendicular tangents");
            source.vertices[1].position.x+=.01f;
            check(!detail::generated(source,compact),"edited source keeps authored topology");
            Scene isolated;auto& physical=isolated.CreateObject("Primitive collision");physical.transform=object->transform;physical.body=object->body;
            check(world.Build(isolated,&resources,error),"generated native body builds through normal runtime");
            const auto center=world.Physics().Raycast({3,2,-2},{0,0,1},4);
            const auto corner=world.Physics().Raycast({3.49f,2.9f,-2},{0,0,1},4);
            check(center.hit&&center.distance>1.4f&&center.distance<1.6f,"actual runtime ray hits the curved primitive surface");
            check(std::string(kind)=="capsule"?!corner.hit:corner.hit,"capsule cap differs physically from cylinder and box bounds");
            world.Destroy();
            const auto count=assets.Records().size();
            const auto child=CreateEditorPrimitive(playerDoc,project,assets,kind,{},primitive,error);
            check(child&&assets.Records().size()==count&&playerDoc.GetScene().Find(child)->render->meshAsset==mesh&&playerDoc.GetScene().Find(child)->body->collisionAsset==shape,"repeated primitives reuse visual geometry without a collision asset");
            check(playerDoc.GetScene().Find(child)->parent==primitive&&playerDoc.GetScene().Find(child)->transform.position==glm::vec3(0),"primitive child creation uses local origin");
            playerDoc.Undo();check(!playerDoc.GetScene().Find(child)&&assets.Find(mesh),"primitive Undo removes only the object and preserves reusable assets");
            {std::ofstream changed(assets.Find(mesh)->path,std::ios::app);changed<<"# user edit\n";}
            check(!CreateEditorPrimitive(playerDoc,project,assets,kind,{},0,error)&&error.find("refusing to overwrite")!=std::string::npos,
                  "edited primitive mesh is preserved and reuse fails with an actionable error");
        }
        EditorDocument gridDoc;
        const auto gridPlayer=CreateEditorPlanarPlayer(gridDoc,project,assets,{2,3,0},0,error,false,true);
        check(gridPlayer&&gridDoc.Selected()==gridPlayer&&gridDoc.SelectedObject()->body&&
              gridDoc.SelectedObject()->body->motion==SceneBodyMotion::Kinematic&&
              gridDoc.SelectedObject()->body->planar->kind==PlanarKind::Box&&
              gridDoc.SelectedObject()->body->planar->lockRotation,"hierarchy grid preset creates selected native kinematic footprint");
        check(gridDoc.SelectedObject()->scripts.size()==1&&ScriptSystem::CheckProjectSources(assets).empty(),"hierarchy grid preset attaches valid editable project source");
        check(world.Build(gridDoc.GetScene(),&resources,error),"hierarchy grid preset builds through normal runtime");
        InputSystem gridInput;world.UpdateScripts(&gridInput,.016f);world.FixedScripts(&gridInput,1.f/60);
        check(world.Scripts()->Diagnostics().empty(),"hierarchy grid controller starts without authority or property errors");world.Destroy();
        ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;io.DisplaySize={1000,800};io.DeltaTime=1.f/60;
        unsigned char* pixels;int width,height;io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
        EditorPanelState state;state.project=&project;state.assets=&assets;state.newScriptName="FromInspector.js";doc.Select(owner);
        auto frame=[&](){ImGui::NewFrame();ImGui::SetNextWindowSize({400,400});ImGui::Begin("Workflow");DrawEditorScriptWorkflow(doc,*doc.SelectedObject(),state);ImGui::End();ImGui::Render();};
        frame();frame();auto* window=ImGui::FindWindowByName("Workflow");
        ImGui::ActivateItemByID(window->GetID("Create script & attach"));frame();frame();
        auto* popup=ImGui::FindWindowByName("Create script");check(popup&&state.newScriptOwner==owner,"inspector button opens named create dialog for the exact object");
        ImGui::ActivateItemByID(popup->GetID("Create & edit"));frame();frame();
        check(!state.editScriptAsset.empty()&&assets.Find(state.editScriptAsset)&&state.revealComponent=="Scripts","actual dialog creates attachment and requests source editor");
        check(doc.SelectedObject()->scripts.size()==2,"UI creates exactly one additional attachment");
        check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),"successful creation closes its modal");
        state.mode=EditorMode::Play;ImGui::ActivateItemByID(window->GetID("Create script & attach"));frame();frame();
        check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),"create/attach is disabled during Play");
        ImGui::DestroyContext();fs::remove_all(root);
        std::cout<<"Editor script workflow: "<<checks<<" checks, 0 failures\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
