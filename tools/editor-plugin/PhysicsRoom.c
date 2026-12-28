// ABI 6 component-service example. Select the floor of a P1 Workshop.
// All authoring is requested through the editor. No engine headers or paths.
#include "JudasEditorPlugin.h"
#include <stdlib.h>
#include <string.h>

static void *create(void) { return calloc(1, sizeof(unsigned)); }

static JudasComponentEdit *component(const JudasComponentUI *ui, uint64_t id, unsigned kind) {
    JudasSceneRequest *r = ui->author.request;
    unsigned i = r->count++;
    r->edits[i].id = id;
    r->edits[i].op = JUDAS_SET_COMPONENT;
    ui->edits[i].kind = kind;
    return &ui->edits[i];
}

static void place(JudasSceneRequest *r, uint64_t id, const char *name, float x, float y, float z) {
    JudasObjectEdit *e = &r->edits[r->count++];
    e->op = JUDAS_CREATE_EMPTY;
    e->id = id;
    e->length = (uint32_t)strlen(name);
    memcpy(e->name, name, e->length);
    e->local = (JudasLocalPose){{x,y,z},{0,0,0},{1,1,1}};
}

static void equip(const JudasComponentUI *ui, const unsigned parts[6]) {
    const JudasAuthorUI *a = &ui->author;
    JudasSceneRequest *r = a->request;
    for (unsigned n=0; n<6; ++n) {
        unsigned i = parts[n];
        const JudasObjectView *o = &a->objects[i];
        JudasComponentEdit *body = component(ui,o->id,JUDAS_BOX_BODY);
        memcpy(body->half_extents,ui->rows[i].values.half_extents,sizeof(body->half_extents));
        body->mass = 2;
        if (n == 5) {
            body->dynamic_body = 1;
            JudasObjectEdit *lift = &r->edits[r->count++];
            lift->op = JUDAS_SET_LOCAL;
            lift->id = o->id;
            lift->local = o->local;
            lift->local.position[1] += 1;
        }
    }
    uint64_t id = a->next_id;
    place(r,id,"Workshop lamp",0,2.4f,0);
    JudasComponentEdit *light = component(ui,id,JUDAS_POINT_LIGHT);
    light->range = 7;
    light->intensity = 3;
    place(r,++id,"Monitor camera",0,2,4);
    component(ui,id,JUDAS_RENDER_CAMERA)->fov = 65;
    place(r,++id,"Walker",-1.8f,1,0);
    JudasComponentEdit *motor = component(ui,id,JUDAS_MOTOR);
    motor->radius = .3f;
    motor->half_height = .6f;
    JudasComponentEdit *box = component(ui,id,JUDAS_BOX_RENDER);
    box->half_extents[0]=box->half_extents[2]=.3f;
    box->half_extents[1]=.9f;
    box->color[0]=.2f; box->color[1]=.6f; box->color[2]=.9f;
}

static int draw(void *instance, const JudasPanelUI *panel) {
    const JudasAuthorUI *a = (const JudasAuthorUI *)panel;
    const JudasComponentUI *ui = (const JudasComponentUI *)panel;
    if (a->size < sizeof(*ui) || ui->version != JUDAS_COMPONENT_SERVICE_V1) {
        panel->text("Requires the Judas component service v1.");
        return 1;
    }
    JudasSceneRequest *r = a->request;
    unsigned *proposal = instance;
    panel->text(a->message);
    if (!a->token) { panel->text(a->blocker); return 1; }
    r->token = a->token;
    r->revision = a->revision;
    if (a->ticket) {
        if (!*proposal) panel->text("Add five static boxes, lift and release the stool, add lamp, monitor camera and walker.");
        else panel->text(*proposal == JUDAS_SCRIPT ? "Attach script to selection." :
                         *proposal == JUDAS_EMITTER ? "Set emitter clip and volume to 50%." :
                         "Set the selected box's shared material.");
        if (panel->button("Apply changes")) {
            r->action = JUDAS_SCENE_APPLY;
            r->ticket = a->ticket;
        } else if (panel->button("Discard")) r->action = JUDAS_SCENE_DISCARD;
        return 1;
    }
    unsigned selected = a->count, count = 0;
    for (unsigned i=0; i<a->count; ++i)
        if (a->objects[i].selected) { ++count; selected=i; }
    if (count != 1 || a->total > JUDAS_SCENE_PAGE) {
        panel->text("Select one object in a small scene (up to 64 objects).");
        return 1;
    }
    const JudasObjectView *o = &a->objects[selected];
    const JudasComponentView *v = &ui->rows[selected];
    panel->text(o->name);
    if (v->reason) { panel->text(v->reason); return 1; }
    static const char *names[] = {"Floor","Back wall","Left wall","Right wall","Workbench","Stool"};
    unsigned parts[6] = {0};
    int ready = o->parent && !strcmp(o->name,"Floor");
    for (unsigned n=0; ready && n<6; ++n) {
        unsigned matches = 0;
        for (unsigned i=0; i<a->count; ++i) {
            if (a->objects[i].parent != o->parent || strcmp(a->objects[i].name,names[n])) continue;
            ++matches;
            parts[n] = i;
            if (!(ui->rows[i].present & JUDAS_BOX_RENDER) || (ui->rows[i].present & JUDAS_BOX_BODY) ||
                !(ui->rows[i].writable & JUDAS_BOX_BODY)) ready = 0;
        }
        if (matches != 1) ready = 0;
    }
    if (!ready) panel->text("For physics, select Floor in a new Room Builder workshop at the origin.");
    else if (panel->button("Preview physics")) {
        *proposal = 0;
        r->action = JUDAS_SCENE_PREVIEW;
        equip(ui,parts);
        return 1;
    }
    if (!(ui->selected_asset_kind & v->writable))
        panel->text("Choose a project material, audio clip or script in Assets.");
    else if (panel->button("Preview binding")) {
        *proposal = ui->selected_asset_kind;
        r->action = JUDAS_SCENE_PREVIEW;
        memcpy(component(ui,o->id,*proposal)->asset,ui->selected_asset,33);
        if (*proposal == JUDAS_EMITTER) ui->edits[0].volume = .5f;
    }
    return 1;
}

const JudasInspectorTool *judas_editor_tool_v1(void) {
    static const JudasInspectorTool tool = {JUDAS_COMPONENT_SERVICE_V1,JUDAS_BOX_RENDER,0};
    return &tool;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p = {JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Physics room",create,draw,free};
    return &p;
}
