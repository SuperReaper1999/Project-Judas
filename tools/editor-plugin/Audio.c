#include "JudasEditorPlugin.h"
#include <stdlib.h>
#include <string.h>

static void *create(void) {
    return malloc(1);
}

static int draw(void *state, const JudasPanelUI *panel) {
    (void)state;
    const JudasAudioUI *ui = (const JudasAudioUI *)panel;
    if (!ui->emitter_name) {
        panel->text("Select one object with an Audio emitter.");
        return 1;
    }
    panel->text(ui->emitter_name);
    panel->text("Current clip");
    panel->text(ui->current_clip ? ui->current_clip : "None or missing");
    if (!ui->proposed_clip) {
        panel->text("Select an audio clip in Assets.");
        return 1;
    }
    panel->text("Proposed clip");
    panel->text(ui->proposed_clip);
    if (ui->assignment_token) {
        if (panel->button("Apply clip"))
            *ui->apply = ui->assignment_token;
    } else if (ui->current_clip && !strcmp(ui->current_clip, ui->proposed_clip))
        panel->text("Already assigned.");
    else
        panel->text("Finish editing or stop Play first.");
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin plugin = {
        JUDAS_EDITOR_AUDIO_ABI, sizeof(JudasEditorPlugin), "Assign sound", create, draw, free};
    return &plugin;
}
