#include "JudasEditorPlugin.h"
#include <stdio.h>
#include <stdlib.h>

static void *create(void) {
    return calloc(1, sizeof(unsigned));
}

static int draw(void *instance, const JudasPanelUI *ui) {
    unsigned *count = instance;
    if (ui->button("Add one"))
        ++*count;
    char label[64];
    snprintf(label, sizeof(label), "Session count: %u", *count);
    ui->text(label);
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin plugin = {
        JUDAS_EDITOR_PLUGIN_ABI, sizeof(JudasEditorPlugin), "Example counter", create, draw, free};
    return &plugin;
}
