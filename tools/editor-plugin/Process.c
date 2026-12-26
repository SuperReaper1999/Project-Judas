#include "JudasEditorPlugin.h"
#include <stdio.h>
#include <stdlib.h>

static void *create(void) { return malloc(1); }

static const char *state_name(uint32_t state) {
    switch (state) {
    case JUDAS_JOB_IDLE: return "Idle";
    case JUDAS_JOB_RUNNING: return "Running";
    case JUDAS_JOB_PAUSING: return "Pausing";
    case JUDAS_JOB_PAUSED: return "Paused";
    case JUDAS_JOB_CANCELLING: return "Cancelling";
    case JUDAS_JOB_CANCELLED: return "Cancelled";
    case JUDAS_JOB_DONE: return "Done";
    case JUDAS_JOB_FAILED: return "Failed";
    default: return "Unknown state";
    }
}

static int draw(void *instance, const JudasPanelUI *panel) {
    (void)instance;
    const JudasProcessUI *job = (const JudasProcessUI *)panel;
    char line[128];
    panel->text(state_name(job->state));
    if (job->total) {
        snprintf(line, sizeof(line), "%u / %u units, metric %.6g",
                 job->completed, job->total, job->metric);
        panel->text(line);
    }
    if (job->error && *job->error)
        panel->text(job->error);
    if (!job->available) {
        panel->text("Open a project in Edit mode to control the configured worker.");
        return 1;
    }
    if (job->state == JUDAS_JOB_IDLE && panel->button("Start job"))
        *job->action = JUDAS_JOB_START;
    if (job->state == JUDAS_JOB_IDLE && panel->button("Restore job"))
        *job->action = JUDAS_JOB_RESTORE;
    if (job->state == JUDAS_JOB_RUNNING && panel->button("Pause job"))
        *job->action = JUDAS_JOB_PAUSE;
    if (job->state == JUDAS_JOB_PAUSED && panel->button("Resume job"))
        *job->action = JUDAS_JOB_RESUME;
    if (job->state == JUDAS_JOB_RUNNING && panel->button("Cancel job"))
        *job->action = JUDAS_JOB_CANCEL;
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin descriptor = {
        JUDAS_EDITOR_PROCESS_ABI, sizeof descriptor, "Job control", create, draw, free};
    return &descriptor;
}
