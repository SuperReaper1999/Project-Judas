#include "JudasEditorPlugin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *create(void) {
    return calloc(1, sizeof(uint64_t));
}
static int draw(void *instance, const JudasPanelUI *panel) {
    const JudasAudioUI *ui = (const JudasAudioUI *)panel;
    uint64_t *first = instance;
    panel->text("Rejected assignment controls");
    if (!*first) {
        if (!ui->assignment_token)
            return 0;
        *first = ui->assignment_token;
        return 1;
    }
    if (!ui->emitter_name || !ui->proposed_clip) {
        if (ui->assignment_token)
            return 0;
        fprintf(stderr, "control: %s\n", ui->emitter_name ? "invalid asset" : "unsupported object");
    } else if (strstr(ui->proposed_clip, "corrupt.wav")) {
        fprintf(stderr, "control: corrupt audio\n");
        *ui->apply = ui->assignment_token;
        return 1;
    } else {
        fprintf(stderr, "control: stale token\n");
    }
    *ui->apply = *first;
    return 1;
}
const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin plugin = {
        JUDAS_EDITOR_AUDIO_ABI, sizeof(JudasEditorPlugin), "Bad assignments", create, draw, free};
    return &plugin;
}
