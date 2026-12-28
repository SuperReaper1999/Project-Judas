// ABI 6 host tasks. No worker executable, path or shell arguments.
#include "JudasEditorPlugin.h"
#include <stdlib.h>

static void *create(void) { return calloc(1,1); }
static int draw(void *instance, const JudasPanelUI *panel) {
    (void)instance;
    const JudasAuthorUI *a=(const JudasAuthorUI *)panel;
    const JudasTaskUI *tasks=(const JudasTaskUI *)panel;
    if (a->size<sizeof(*tasks) || tasks->version!=JUDAS_TASK_SERVICE_V1) {
        panel->text("Requires host tasks v1.");
        return 1;
    }
    panel->text("Select a static navigation surface.");
    panel->text(a->message);
    if (!a->token) { panel->text(a->blocker); return 1; }
    JudasSceneRequest *r=a->request;
    r->token=a->token;
    r->revision=a->revision;
    if (a->status==JUDAS_TASK_RUNNING || a->ticket) {
        if (a->ticket && panel->button("Bind bake")) {
            r->action=JUDAS_SCENE_APPLY;
            r->ticket=a->ticket;
        } else if (panel->button("Cancel")) r->action=JUDAS_SCENE_DISCARD;
    } else {
        if (panel->button("Check sources")) *tasks->start_kind=JUDAS_CHECK_NAVIGATION;
        else if (panel->button("Bake navigation")) *tasks->start_kind=JUDAS_BAKE_NAVIGATION;
        if (*tasks->start_kind) r->action=JUDAS_START_TASK;
    }
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p={JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Routes",create,draw,free};
    return &p;
}
