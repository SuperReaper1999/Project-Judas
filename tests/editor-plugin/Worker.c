#include "JudasEditorPlugin.h"
#include <stdlib.h>

static void *create(void) { return malloc(1); }

static int draw(void *instance, const JudasPanelUI *panel) {
    (void)instance;
    const JudasProcessUI *job = (const JudasProcessUI *)panel;
    if (!job->available)
        return 1;
    if (job->state == JUDAS_JOB_IDLE && panel->button("Start job"))
        *job->action = JUDAS_JOB_START;
    if (job->state == JUDAS_JOB_RUNNING && panel->button("Pause job"))
        *job->action = JUDAS_JOB_PAUSE;
    if (job->state == JUDAS_JOB_PAUSED && panel->button("Resume job"))
        *job->action = JUDAS_JOB_RESUME;
    if (job->state == JUDAS_JOB_RUNNING && panel->button("Cancel job"))
        *job->action = JUDAS_JOB_CANCEL;
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin descriptor = {JUDAS_EDITOR_PROCESS_ABI, sizeof descriptor,
                                                 "Job control", create, draw, free};
    return &descriptor;
}
