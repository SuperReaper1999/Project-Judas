#include "JudasEditorPlugin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct State {
    uint64_t stale;
    unsigned step;
};

static void *create(void) {
    return calloc(1, sizeof(struct State));
}

static int draw(void *instance, const JudasPanelUI *panel) {
    struct State *state = instance;
    const JudasSelectionUI *ui = (const JudasSelectionUI *)panel;
    JudasRenameRequest *out = ui->rename;
    panel->text("Testing rejected requests");
    if (!ui->project_name) {
        if (ui->selection_token || ui->selected_name)
            return 0;
        fprintf(stderr, "plugin control: closed project\n");
    }
    if (!ui->selection_token) {
        out->token = state->stale;
        out->length = 1;
        out->name[0] = 'X';
        fprintf(stderr, "plugin control: unavailable\n");
        return 1;
    }
    if (!ui->selected_name || !*ui->selected_name)
        return 0;
    out->token = ui->selection_token;
    switch (state->step++) {
    case 0:
        state->stale = out->token;
        out->length = JUDAS_EDITOR_NAME_BYTES + 1;
        fprintf(stderr, "plugin control: oversized\n");
        break;
    case 1:
        out->length = 1;
        out->name[0] = (char)0xff;
        fprintf(stderr, "plugin control: malformed UTF-8\n");
        break;
    case 3:
        out->token = state->stale;
        out->length = 1;
        out->name[0] = 'X';
        fprintf(stderr, "plugin control: stale\n");
        break;
    default:
        memcpy(out->name, "a\nb", 3);
        out->length = 3;
        fprintf(stderr, "plugin control: newline\n");
    }
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin plugin = {
        JUDAS_EDITOR_SELECTION_ABI, sizeof(JudasEditorPlugin), "Rejected edits", create, draw, free};
    return &plugin;
}
