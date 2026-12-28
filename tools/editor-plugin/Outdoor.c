// Highlands outdoor fixture. Only the host opens files or mints identities.
#include "JudasEditorPlugin.h"
#include <stdlib.h>
#include <string.h>

static void *create(void) { return calloc(1,1); }

static int draw(void *instance, const JudasPanelUI *panel) {
    (void)instance;
    const JudasAuthorUI *a=(const JudasAuthorUI *)panel;
    const JudasProjectUI *p=(const JudasProjectUI *)panel;
    const JudasOutdoorUI *out=(const JudasOutdoorUI *)panel;
    if (a->size<sizeof(*out) || out->version!=JUDAS_OUTDOOR_SERVICE_V1) {
        panel->text("Requires outdoor service v1.");
        return 1;
    }
    panel->text(a->project_name ? a->project_name : "Open a project.");
    panel->text(a->message);
    if (!a->token) { panel->text(a->blocker); return 1; }
    JudasSceneRequest *r=a->request;
    r->token=a->token;
    r->revision=a->revision;
    if (a->ticket) {
        if (panel->button("Apply preview")) { r->action=JUDAS_SCENE_APPLY; r->ticket=a->ticket; }
        else if (panel->button("Discard")) r->action=JUDAS_SCENE_DISCARD;
        return 1;
    }
    JudasOutdoorEdit *e=out->edit;
    e->owner=a->selected_id;
    if (panel->button("Raise ground")) {
        e->kind=JUDAS_RAISE; e->count=1; e->size=3; e->amount=.6f;
        e->points[0][0]=-10;
    } else if (panel->button("Add path")) {
        e->kind=JUDAS_ROAD; e->owner=0; e->count=2; e->size=3;
        e->points[0][0]=-8; e->points[1][0]=8;
        e->points[0][2]=e->points[1][2]=13;
        e->points[0][1]=e->points[1][1]=.94f;
    } else if (panel->button("Carve pond")) {
        e->kind=JUDAS_POND; e->count=4; e->size=2; e->amount=2; e->level=1;
        const float corners[4][3]={{6,0,-4},{14,0,-4},{14,0,4},{6,0,4}};
        memcpy(e->points,corners,sizeof corners);
    } else if (panel->button("Bind workshop HUD")) {
        e->kind=JUDAS_HUD;
        strcpy(e->ui_asset,"bd7a9cddb5b85ee03930a88f173acc8b");
    } else if (panel->button("Link banks")) {
        e->kind=JUDAS_NAV_LINK; e->count=2; e->size=.5f;
        e->points[0][0]=5; e->points[1][0]=15;
        e->points[0][1]=e->points[1][1]=1;
    } else if (panel->button("Raise planet")) {
        e->kind=JUDAS_PLANET_HEIGHT; e->count=1; e->size=4; e->amount=.5f;
        e->points[0][1]=1;
    } else return 1;
    p->edit->op=JUDAS_OUTDOOR;
    r->action=JUDAS_SCENE_PREVIEW;
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p={JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Outdoor",create,draw,free};
    return &p;
}
