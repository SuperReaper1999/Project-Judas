// Adversarial and positive requests through the borrowed public ABI only.
#include "JudasEditorPlugin.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct State { unsigned step; uint64_t token, ticket, first; };
static void *create(void) { return calloc(1, sizeof(struct State)); }

static JudasObjectEdit op(unsigned kind, uint64_t id, uint64_t parent) {
    JudasObjectEdit e = {0};
    e.op = kind;
    e.id = id;
    e.parent = parent;
    e.length = 4;
    memcpy(e.name, "Part", 4);
    for (int i=0; i<3; ++i) e.local.scale[i] = 1;
    return e;
}

static int draw(void *instance, const JudasPanelUI *panel) {
    struct State *s = instance;
    const JudasAuthorUI *ui = (const JudasAuthorUI *)panel;
    JudasSceneRequest *r = ui->request;
    panel->text("Scene authoring controls");
    r->token = ui->token;
    r->revision = ui->revision;
    if (getenv("AUTHOR_PLAY_CONTROL")) {
        if (!ui->token && ui->blocker && strstr(ui->blocker,"Stop Play")) {
            fprintf(stderr,"refused in Play %u\n",ui->status);
            r->action = JUDAS_SCENE_PREVIEW;
            r->count = 1;
            r->edits[0] = op(JUDAS_CREATE_EMPTY,ui->next_id,0);
        }
        return 1;
    }
    if (!ui->token || !ui->project_name || !ui->count) return 0;
    unsigned step = s->step++;
    if (!step) { s->first=ui->next_id; s->token=ui->token; }
    uint64_t id=s->first;
    if (step>=1 && step<=11) {
        if (ui->status!=JUDAS_SCENE_REJECTED || ui->ticket || ui->dirty || ui->next_id!=id) return 0;
        fprintf(stderr,"rejection %u: %s\n",step,ui->message);
    }
    if (step>16) return 1;
    r->action=JUDAS_SCENE_PREVIEW;
    r->count=2;
    r->edits[0]=op(JUDAS_CREATE_EMPTY,id,0);
    r->edits[1]=op(JUDAS_CREATE_EMPTY,id+1,id);
    switch (step) {
    case 0: ++r->revision; break;
    case 1: r->token=s->token; break;
    case 2: r->count=JUDAS_SCENE_BATCH+1; break;
    case 3: r->edits[1].local.scale[1]=0; break;
    case 4: r->edits[1].local.position[0]=NAN; break;
    case 5: r->edits[1].name[0]=(char)0xff; break;
    case 6: r->edits[1].id=id; break;
    case 7: r->edits[1].parent=id+99; break;
    case 8: r->edits[r->count++]=op(JUDAS_SET_PARENT,id,id+1); break;
    case 9: r->edits[r->count++]=op(JUDAS_REMOVE,id,0); break;
    case 10: r->edits[1]=op(999,id,0); break;
    case 11:
        r->edits[r->count++]=op(JUDAS_DUPLICATE,id+1,0);
        r->edits[r->count++]=op(JUDAS_SET_PARENT,id+2,0);
        r->edits[r->count++]=op(JUDAS_REMOVE,id+1,0);
        r->edits[r->count++]=op(JUDAS_RENAME,id+2,0);
        memcpy(r->edits[5].name,"Desk",4);
        r->edits[r->count++]=op(JUDAS_SET_LOCAL,id+2,0);
        r->edits[6].local.position[1]=3;
        r->edits[6].local.rotation_degrees[2]=45;
        r->edits[6].local.scale[0]=2;
        break;
    case 12:
        if (!ui->ticket || ui->dirty || ui->status!=JUDAS_SCENE_READY) return 0;
        r->count=0; r->action=JUDAS_SCENE_APPLY; r->ticket=s->ticket=ui->ticket;
        break;
    case 13: {
        const JudasObjectView *o=&ui->objects[ui->count-1];
        if (!ui->dirty || ui->ticket || ui->next_id!=id+3 || o->id!=id+2 || o->parent ||
            strcmp(o->name,"Desk") || o->local.position[1]!=3 || o->local.scale[0]!=2 ||
            fabsf(o->local.rotation_degrees[2]-45)>.001f) return 0;
        r->count=0; r->action=JUDAS_SCENE_SELECT; r->target=o->id;
        break;
    }
    case 14:
        if (ui->selected_id!=id+2 || !ui->objects[ui->count-1].selected) return 0;
        r->count=0; r->action=JUDAS_SCENE_APPLY; r->ticket=s->ticket;
        break;
    case 15:
        if (ui->status!=JUDAS_SCENE_REJECTED || ui->next_id!=id+3) return 0;
        r->count=0; r->action=JUDAS_SCENE_READ_PAGE; r->offset=1;
        break;
    case 16:
        if (ui->offset!=1 || ui->count!=2 || ui->objects[0].id!=id || ui->objects[1].id!=id+2) return 0;
        r->action=JUDAS_SCENE_NONE;
        fprintf(stderr,"mixed batch and replay refusal passed\n");
        break;
    }
    return 1;
}
const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p = {JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Author tests",create,draw,free};
    return &p;
}
