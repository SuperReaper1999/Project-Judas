// Deterministic ABI 6 consumer. The host compiles a preview without running it.
#include "JudasEditorPlugin.h"
#include <stdlib.h>
#include <string.h>

static const char lift[] =
    "export default class Lift {\n"
    "  constructor({entity}) { this.entity = entity; }\n"
    "  start() { this.entity.transform = {position:{x:0,y:1,z:0}}; }\n"
    "}\n";

static void *create(void) { return calloc(1,1); }
static int draw(void *instance,const JudasPanelUI *panel) {
    (void)instance;
    const JudasAuthorUI *a=(const JudasAuthorUI *)panel;
    const JudasScriptUI *s=(const JudasScriptUI *)panel;
    if (a->size<sizeof(*s) || s->version!=JUDAS_SCRIPT_SERVICE_V1) {
        panel->text("Requires script service v1.");
        return 1;
    }
    panel->text(a->message);
    panel->text(s->diagnostic);
    if (!a->token) { panel->text(a->blocker); return 1; }
    JudasSceneRequest *r=a->request;
    JudasScriptEdit *e=s->edit;
    r->token=a->token;
    r->revision=a->revision;
    if (a->ticket || a->status==JUDAS_SCRIPT_CHECKING) {
        if (a->ticket && panel->button("Apply checked change")) {
            r->ticket=a->ticket;
            r->action=JUDAS_SCENE_APPLY;
        } else if (panel->button("Cancel")) r->action=JUDAS_SCENE_DISCARD;
        if (*s->original) { panel->text("Saved"); panel->text(s->original); }
        if (*s->proposed) { panel->text("Proposed"); panel->text(s->proposed); }
        else panel->text("Attach Lift to the selected object.");
        return 1;
    }
    if (panel->button("Check new Lift script")) {
        strcpy(e->name,"Lift");
        e->length=sizeof(lift)-1;
        memcpy(e->buffer,lift,e->length);
        r->action=JUDAS_SCRIPT_CHECK;
        return 1;
    }
    const JudasComponentUI *c=&s->project.components;
    if (c->selected_asset_kind!=JUDAS_SCRIPT) {
        panel->text("Choose Lift/behaviour.js in Assets.");
        return 1;
    }
    int sample=0;
    for (unsigned i=0;i<s->project.count;++i) {
        const JudasLibraryEntry *asset=&s->project.assets[i];
        if (!strcmp(asset->id,c->selected_asset) && strstr(asset->label,"/Lift/behaviour.js")) sample=1;
    }
    if (!sample) { panel->text("Select Lift/behaviour.js on the first asset page."); return 1; }
    if (strcmp(s->source_id,c->selected_asset)) {
        if (panel->button("Read selected script")) {
            strcpy(e->id,c->selected_asset);
            r->action=JUDAS_SCRIPT_READ;
        }
    } else if (!strcmp(s->original,lift)) {
        if (panel->button("Check two metre height")) {
            strcpy(e->id,s->source_id);
            e->length=sizeof(lift)-1;
            memcpy(e->buffer,lift,e->length);
            e->buffer[strstr(lift,"y:1")-lift+2]='2';
            r->action=JUDAS_SCRIPT_CHECK;
        }
    } else panel->text("Only the original Lift sample can be revised here.");
    unsigned selected=0;
    for (unsigned i=0;i<a->count;++i) selected+=a->objects[i].selected;
    if (selected==1 && a->total==a->count && panel->button("Preview attachment")) {
        r->action=JUDAS_SCENE_PREVIEW;
        r->count=1;
        r->edits[0].id=a->selected_id;
        r->edits[0].op=JUDAS_SET_COMPONENT;
        c->edits[0].kind=JUDAS_SCRIPT;
        strcpy(c->edits[0].asset,c->selected_asset);
    }
    return 1;
}
const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p={JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Lift",create,draw,free};
    return &p;
}
