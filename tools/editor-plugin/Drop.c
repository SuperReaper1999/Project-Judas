#include "JudasEditorPlugin.h"
#include <stdio.h>
#include <stdlib.h>

static void *create(void) { return malloc(1); }

static int draw(void *instance, const JudasPanelUI *panel) {
    (void)instance;
    const JudasSimulationUI *ui = (const JudasSimulationUI *)panel;
    panel->text("Sphere drop from 2 m");
    panel->text("4 seconds at 120 Hz");
    if (!ui->available) {
        panel->text("Open a project in Edit mode.");
        return 1;
    }
    char line[96];
    if (*ui->error)
        panel->text(ui->error);
    if (ui->state == JUDAS_DROP_RUNNING) {
        snprintf(line, sizeof(line), "%u / %u steps", ui->completed_steps, ui->total_steps);
        panel->text(line);
        if (panel->button("Cancel drop"))
            ui->request->action = JUDAS_DROP_CANCEL;
        return 1;
    }
    if (ui->state == JUDAS_DROP_COMPLETE) {
        snprintf(line, sizeof(line), "Centre height: %.3f m", ui->final_height);
        panel->text(line);
        snprintf(line, sizeof(line), "Peak descent: %.3f m/s", ui->peak_downward_speed);
        panel->text(line);
    } else if (ui->state == JUDAS_DROP_CANCELLED)
        panel->text("Drop cancelled.");
    if (panel->button("Run drop"))
        *ui->request = (JudasDropRequest){JUDAS_DROP_START, 480, 2.f};
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin plugin = {
        JUDAS_EDITOR_SIMULATION_ABI, sizeof(JudasEditorPlugin), "Drop test", create, draw, free};
    return &plugin;
}
