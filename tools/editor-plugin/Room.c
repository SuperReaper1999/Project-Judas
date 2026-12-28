// SDK-only example. A visual blockout with a real editable hierarchy.
#include "JudasEditorPlugin.h"
#include <stdlib.h>
#include <string.h>

struct Part {
    const char *name;
    float centre[3], half[3];
};
static const struct Part parts[] = {
    {"Floor", {0,-.1f,0}, {3,.1f,2}},
    {"Back wall", {0,1.5f,2}, {3,1.5f,.08f}},
    {"Left wall", {-3,1.5f,0}, {.08f,1.5f,2}},
    {"Right wall", {3,1.5f,0}, {.08f,1.5f,2}},
    {"Workbench", {0,.4f,1}, {1,.4f,.4f}},
    {"Stool", {0,.25f,0}, {.25f,.25f,.25f}}
};

struct Room { uint64_t floor, revision; int moving; };
static void *create(void) { return calloc(1, sizeof(struct Room)); }

static void add(JudasSceneRequest *r, uint64_t id, uint64_t parent, const char *name) {
    JudasObjectEdit *e = &r->edits[r->count++];
    e->id = id;
    e->op = parent ? JUDAS_CREATE_BOX : JUDAS_CREATE_EMPTY;
    e->parent = parent;
    e->length = (uint32_t)strlen(name);
    memcpy(e->name, name, e->length);
    for (int i = 0; i < 3; ++i) e->local.scale[i] = 1;
}

static int draw(void *instance, const JudasPanelUI *panel) {
    const JudasAuthorUI *ui = (const JudasAuthorUI *)panel;
    if (ui->service != JUDAS_SCENE_SERVICE_V1 || ui->size < sizeof(*ui)) return 0;
    struct Room *room = instance;
    if (!ui->token) {
        panel->text(ui->blocker);
        return 1;
    }
    JudasSceneRequest *r = ui->request;
    r->token = ui->token;
    r->revision = ui->revision;
    panel->text(ui->scene_name);
    panel->text("Open room at the origin, 6 x 4 m. Visual boxes only.");
    panel->text(ui->message);
    if (ui->ticket) {
        if (room->moving) panel->text("Move the stool half a metre right along its local X axis.");
        else panel->text("Add Workshop with floor, three walls, workbench and stool. One Undo removes the room.");
        if (panel->button(room->moving ? "Apply move" : "Apply room")) {
            r->action = JUDAS_SCENE_APPLY;
            r->ticket = ui->ticket;
            room->revision = ui->revision + 1;
        } else if (panel->button("Discard")) r->action = JUDAS_SCENE_DISCARD;
    } else if (panel->button("Preview room")) {
        room->moving = 0;
        r->action = JUDAS_SCENE_PREVIEW;
        add(r, ui->next_id, 0, "Workshop");
        room->floor = ui->next_id + 1;
        for (unsigned i = 0; i < sizeof(parts)/sizeof(*parts); ++i) {
            add(r, room->floor+i, ui->next_id, parts[i].name);
            JudasObjectEdit *e = &r->edits[i+1];
            memcpy(e->local.position, parts[i].centre, sizeof(parts[i].centre));
            memcpy(e->half_extents, parts[i].half, sizeof(parts[i].half));
        }
    } else if (ui->status == JUDAS_SCENE_DONE && room->floor && room->revision == ui->revision) {
        if (panel->button("Frame floor")) {
            r->action = JUDAS_SCENE_FRAME;
            r->target = room->floor;
        }
        // The optional adjustment is offered when this stool is on the visible API page.
        for (uint32_t i = 0; i < ui->count; ++i) {
            const JudasObjectView *o = &ui->objects[i];
            if (o->id != room->floor+5 || o->parent != room->floor-1 || strcmp(o->name,"Stool")) continue;
            if (panel->button("Preview stool move")) {
                room->moving = 1;
                r->action = JUDAS_SCENE_PREVIEW;
                r->count = 1;
                r->edits[0].op = JUDAS_SET_LOCAL;
                r->edits[0].id = o->id;
                r->edits[0].local = o->local;
                r->edits[0].local.position[0] += .5f;
            }
        }
    }
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin plugin = {
        JUDAS_EDITOR_AUTHOR_ABI, sizeof(JudasEditorPlugin), "Room builder", create, draw, free};
    return &plugin;
}
