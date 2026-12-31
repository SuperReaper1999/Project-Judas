// Deterministic SDK consumer for the blank Beacon starter. No file or engine access.
#include "JudasEditorPlugin.h"
#include <stdlib.h>
#include <string.h>

#define HUD "c44021ca841840b2a61973cb8d5d2748"
static const char game[] =
"import {input,world,ui,console} from 'judas';\n"
"export default class BeaconRun {\n"
"  constructor({entity}) { this.player=entity; this.phase=0; }\n"
"  start() {\n"
"    this.spawn=this.player.transform.position;\n"
"    this.key=world.entity('2'); this.home=this.key.transform.position;\n"
"    this.exit=world.entity('3'); this.trap=world.entity('4');\n"
"    this.label=ui.get('ui_" HUD "').get('status');\n"
"    this.reset();\n"
"  }\n"
"  reset() {\n"
"    this.player.transform={position:this.spawn}; this.key.transform={position:this.home};\n"
"    this.phase=0; this.label.text='BEACON RUN     /     WASD    Collect gold, then reach green. Avoid red.    R   Restart';\n"
"    console.log('BEACON ready');\n"
"  }\n"
"  fixedUpdate(dt) {\n"
"    if(input.pressed('reset')) {this.reset(); return;}\n"
"    if(this.phase>=2) return;\n"
"    const p=this.player.transform.position;\n"
"    const dx=input.axis('move_x'), dy=input.axis('move_y');\n"
"    const step=6*dt/Math.max(1,Math.hypot(dx,dy));\n"
"    const x=Math.max(-6,Math.min(6,p.x-step*dx)), y=Math.max(-3,Math.min(3,p.y+step*dy));\n"
"    this.player.transform={position:{x,y,z:0}};\n"
"    const red=this.trap.transform.position, goal=this.exit.transform.position;\n"
"    if(Math.abs(x-red.x)<0.85 && Math.abs(y-red.y)<1.15) {\n"
"      this.phase=2; this.label.text='SIGNAL LOST     /     Press R to restart'; console.log('BEACON lost');\n"
"    } else if(this.phase===0 && Math.hypot(x-this.home.x,y-this.home.y)<0.65) {\n"
"      this.phase=1; this.key.transform={position:{x:0,y:0,z:2}};\n"
"      this.label.text='BEACON ONLINE     /     Reach the green dock'; console.log('BEACON armed');\n"
"    } else if(this.phase===1 && Math.hypot(x-goal.x,y-goal.y)<0.7) {\n"
"      this.phase=3; this.label.text='DELIVERED     /     Press R to play again'; console.log('BEACON delivered');\n"
"    }\n"
"  }\n"
"  update(dt) { world.setView({position:{x:0,y:0,z:-9},rotation:{w:0,x:0,y:1,z:0}},56); }\n"
"}\n";

struct Part { const char *name; float x,y,z,w,h,r,g,b; };
static const struct Part parts[]={
    {"Courier",-5,0,0,.3f,.3f,.08f,.85f,1},
    {"Beacon",0,2,0,.32f,.32f,1,.68f,.04f},
    {"Dock",5,0,-.3f,.52f,.72f,.1f,.92f,.42f},
    {"Hazard",0,0,0,.55f,.85f,1,.09f,.12f},
    {"Board",0,0,-.8f,6.6f,3.6f,.045f,.08f,.15f},
    {"Rim",0,0,-1,6.72f,3.72f,.16f,.33f,.48f},
    {"North rail",0,3.3f,-.52f,6.25f,.015f,.29f,.55f,.65f},
    {"South rail",0,-3.3f,-.52f,6.25f,.015f,.29f,.55f,.65f}
};
#define PARTS (sizeof(parts)/sizeof(parts[0]))
static void layout(const JudasComponentUI *c) {
    JudasSceneRequest *r=c->author.request;
    r->action=JUDAS_SCENE_PREVIEW;
    for(unsigned i=0;i<PARTS;++i) {
        const struct Part *p=&parts[i];
        JudasObjectEdit *e=&r->edits[r->count++];
        e->op=JUDAS_CREATE_EMPTY; e->id=i+1;
        e->length=(uint32_t)strlen(p->name); memcpy(e->name,p->name,e->length);
        for(int j=0;j<3;++j) e->local.scale[j]=1;
        /* Layout is screen-relative. Face the editor's initial +Z view. */
        e->local.position[0]=-p->x; e->local.position[1]=p->y; e->local.position[2]=-p->z;
        JudasComponentEdit *box=&c->edits[r->count];
        e=&r->edits[r->count++];
        e->op=JUDAS_SET_COMPONENT; e->id=i+1;
        box->kind=JUDAS_BOX_RENDER;
        box->half_extents[0]=p->w; box->half_extents[1]=p->h; box->half_extents[2]=.08f;
        box->color[0]=p->r; box->color[1]=p->g; box->color[2]=p->b;
    }
}

static void *create(void) { return calloc(1,1); }
static int draw(void *instance,const JudasPanelUI *panel) {
    (void)instance;
    const JudasOutdoorUI *out=(const JudasOutdoorUI *)panel;
    const JudasAuthorUI *a=(const JudasAuthorUI *)panel;
    if(a->size<sizeof(*out) || out->version!=JUDAS_OUTDOOR_SERVICE_V1) {
        panel->text("Requires outdoor service v1."); return 1;
    }
    const JudasProjectUI *lib=&out->script.project;
    JudasSceneRequest *r=a->request;
    panel->text("Beacon Run");
    panel->text(a->message);
    panel->text(out->script.diagnostic);
    if(!a->token){panel->text(a->blocker); return 1;}
    r->token=a->token; r->revision=a->revision;
    if(a->status==JUDAS_SCRIPT_CHECKING || a->ticket) {
        if(a->ticket && panel->button("Apply")) {
            r->action=JUDAS_SCENE_APPLY; r->ticket=a->ticket;
        } else if(panel->button("Discard")) {r->action=JUDAS_SCENE_DISCARD;}
        if(*out->script.proposed) panel->text(out->script.proposed);
        return 1;
    }
    int hud=0;
    const char *script=NULL;
    for(unsigned i=0;i<lib->count;++i) {
        const JudasLibraryEntry *asset=&lib->assets[i];
        if(asset->unavailable) continue;
        if(!strcmp(asset->id,HUD)) hud=1;
        if(asset->kind==JUDAS_LIBRARY_SCRIPT && !strcmp(asset->label,"Assets/Beacon/behaviour.js")) script=asset->id;
    }
    if(!a->project_name || strcmp(a->project_name,"Beacon Starter") || !hud || lib->more) {
        panel->text("Open the supplied Beacon Starter."); return 1;
    }
    if(!a->total && a->next_id==1) {

        panel->text("Create eight editable objects in one scene edit.");
        if(panel->button("Preview arena")) layout(&lib->components);
        return 1;
    }
    if(a->count!=PARTS || a->total!=PARTS) {panel->text("Use the original arena layout."); return 1;}
    for(unsigned i=0;i<PARTS;++i)
        if(a->objects[i].id!=i+1 || strcmp(a->objects[i].name,parts[i].name)) {
            panel->text("Restore the original object IDs and names to continue."); return 1;
        }
    if(lib->components.rows[0].script_count) {
        panel->text("Press Ctrl+S to save the scene, then Play. WASD moves. R restarts."); return 1;
    }
    if(!script) {
        panel->text("Check movement, hazards and delivery rules before creating the script.");
        if(panel->button("Check rules")) {
            JudasScriptEdit *e=out->script.edit;
            strcpy(e->name,"Beacon"); e->length=sizeof(game)-1; memcpy(e->buffer,game,e->length);
            r->action=JUDAS_SCRIPT_CHECK;
        }
    } else if(!(lib->components.rows[0].present & JUDAS_BOUND_UI)) {
        panel->text("Bind the starter label to Courier.");
        if(panel->button("Preview HUD")) {
            lib->edit->op=JUDAS_OUTDOOR;
            out->edit->kind=JUDAS_HUD; out->edit->owner=1; strcpy(out->edit->ui_asset,HUD);
            r->action=JUDAS_SCENE_PREVIEW;
        }
    } else if(strcmp(out->script.source_id,script)) {
        if(panel->button("Read rules")) {
            strcpy(out->script.edit->id,script);
            r->action=JUDAS_SCRIPT_READ;
        }
    } else if(strcmp(out->script.original,game)) {
        panel->text("Rules were edited. Review and attach manually.");
    } else if(panel->button("Preview rules")) {
        r->action=JUDAS_SCENE_PREVIEW; r->count=1;
        r->edits[0].id=1; r->edits[0].op=JUDAS_SET_COMPONENT;
        lib->components.edits[0].kind=JUDAS_SCRIPT; strcpy(lib->components.edits[0].asset,script);
    }
    return 1;
}
const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p={JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Game Builder",create,draw,free};
    return &p;
}
