#include "JudasEditorPlugin.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

static void *create(void) { return calloc(1,sizeof(unsigned)); }

static int draw(void *instance, const JudasPanelUI *panel) {
    const JudasComponentUI *ui=(const JudasComponentUI *)panel;
    const JudasAuthorUI *a=&ui->author;
    unsigned *i=instance;
    if (a->size<sizeof(*ui) || !a->token || a->next_id!=9 || a->ticket) return 0;
    if (*i && a->status!=JUDAS_SCENE_REJECTED) return 0;
    if (*i==11) return 1;
    if (*i==10) { fprintf(stderr,"rejected all component batches\n"); ++*i; return 1; }
    JudasSceneRequest *r=a->request;
    r->action=JUDAS_SCENE_PREVIEW;
    r->token=a->token;
    r->revision=a->revision;
    r->count=2;
    r->edits[0].op=r->edits[1].op=JUDAS_SET_COMPONENT;
    r->edits[0].id=r->edits[1].id=3;
    ui->edits[0]=(JudasComponentEdit){.kind=JUDAS_BOX_BODY,.mass=1,.half_extents={1,1,1}};
    JudasComponentEdit *e=&ui->edits[1];
    switch ((*i)++) {
    case 0: e->kind=JUDAS_MOTOR; e->radius=.3f; e->half_height=.6f; break;
    case 1: *e=ui->edits[0]; e->mass=NAN; break;
    case 2: e->kind=JUDAS_POINT_LIGHT; e->range=4; e->intensity=-1; break;
    case 3: e->kind=JUDAS_RENDER_CAMERA; e->fov=190; break;
    case 4: e->kind=JUDAS_MATERIAL; strcpy(e->asset,"60606060606060606060606060606004"); break;
    case 5: e->kind=JUDAS_SCRIPT; strcpy(e->asset,"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"); break;
    case 6: e->kind=JUDAS_BOX_RENDER; e->half_extents[0]=-1; break;
    case 7: e->kind=JUDAS_MATERIAL; strcpy(e->asset,"cccccccccccccccccccccccccccccccc"); break;
    case 8: r->edits[1].op=JUDAS_SET_LOCAL;
            for (int k=0;k<3;++k) r->edits[1].local.scale[k]=2;
            break;
    case 9: e->kind=JUDAS_SCRIPT; strcpy(e->asset,"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
            ui->edits[0]=*e; break;
    }
    return 1;
}
const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p={JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Component controls",create,draw,free};
    return &p;
}
