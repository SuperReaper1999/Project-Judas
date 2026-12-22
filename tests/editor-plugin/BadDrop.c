#include "JudasEditorPlugin.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static void *create(void) { return calloc(1, sizeof(unsigned)); }

static int draw(void *instance, const JudasPanelUI *panel) {
    const JudasSimulationUI *ui = (const JudasSimulationUI *)panel;
    static const JudasDropRequest cases[] = {
        {JUDAS_DROP_START, 0, 2}, {JUDAS_DROP_START, 1201, 2},
        {JUDAS_DROP_START, 10, NAN}, {JUDAS_DROP_START, 10, 21},
        {JUDAS_DROP_START, 10, 0}, {99, 100, 2}};
    unsigned *i = instance;
    if (*i && (ui->state != JUDAS_DROP_FAILED || !*ui->error || ui->completed_steps))
        return 0;
    if (*i < sizeof(cases) / sizeof(cases[0]))
        *ui->request = cases[(*i)++];
    else
        fprintf(stderr, "all invalid requests rejected\n");
    panel->text(ui->error);
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin plugin = {
        JUDAS_EDITOR_SIMULATION_ABI, sizeof(JudasEditorPlugin), "Invalid drops", create, draw, free};
    return &plugin;
}
