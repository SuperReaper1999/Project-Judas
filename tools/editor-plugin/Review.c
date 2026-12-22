#include "JudasEditorPlugin.h"
#include <stdlib.h>
#include <string.h>

static void *create(void) {
    return malloc(1);
}

static int draw(void *instance, const JudasPanelUI *panel) {
    (void)instance;
    const JudasSelectionUI *ui = (const JudasSelectionUI *)panel;
    const char prefix[] = "Review - ";
    panel->text(ui->project_name ? ui->project_name : "No project open");
    panel->text(ui->selected_name ? ui->selected_name : "Select one object");
    if (!ui->selection_token) {
        panel->text("Available in Edit mode with one selected object.");
        return 1;
    }
    size_t n = strlen(ui->selected_name);
    size_t k = sizeof(prefix) - 1;
    if (n + k > JUDAS_EDITOR_NAME_BYTES)
        panel->text("Name too long to prefix.");
    else if (strncmp(ui->selected_name, prefix, k) == 0)
        panel->text("Already marked for review.");
    else if (panel->button("Mark for review")) {
        memcpy(ui->rename->name, prefix, k);
        memcpy(ui->rename->name + k, ui->selected_name, n);
        ui->rename->length = (uint32_t)(n + k);
        ui->rename->token = ui->selection_token;
    }
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin plugin = {
        JUDAS_EDITOR_SELECTION_ABI, sizeof(JudasEditorPlugin), "Review selection", create, draw, free};
    return &plugin;
}
