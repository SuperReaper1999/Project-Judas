// External consumer. No editor headers or paths beyond the public ABI.
#include "JudasEditorPlugin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *create(void) { return calloc(1, 32); }
static int draw(void *state, const JudasPanelUI *panel) {
    const JudasAuthorUI *a = (const JudasAuthorUI *)panel;
    const JudasTextUI *ui = (const JudasTextUI *)panel;
    if (a->service != JUDAS_SCENE_SERVICE_V1 || a->size < sizeof(JudasContextUI) ||
        ui->context.version != JUDAS_CONTEXT_SERVICE_V1 || a->size < sizeof(*ui) ||
        ui->version != JUDAS_TEXT_SERVICE_V1 || !ui->input_text) return 0;
    char invalid[] = "\xc0\x80", shortbuf[] = "ok";
    if (ui->input_text("Invalid",invalid,sizeof invalid)!=-1 ||
        ui->input_text("Short",shortbuf,2)!=-1 ||
        ui->input_text("Large",shortbuf,JUDAS_TEXT_CAPACITY+1)!=-1 ||
        ui->input_text("Bad\nlabel",shortbuf,3)!=-1 || strcmp(shortbuf,"ok")) return 0;
    if (ui->input_text("Prompt",state,32)<0) return 0;
    if (!!ui->context.context_epoch != !!a->token) return 0;
    if (a->token) {
        if (strcmp(a->project_name,"Palette Fixture") || strcmp(a->scene_name,"New document")) return 0;
        fprintf(stderr,"eligible %llu %llu %llu [%s]\n",(unsigned long long)ui->context.context_epoch,
                (unsigned long long)a->revision,(unsigned long long)a->selected_id,(char*)state);
    } else if (a->blocker && strstr(a->blocker,"Stop Play")) fprintf(stderr,"Play blocked\n");
    if (panel->button("Preview") && a->token) {
        JudasSceneRequest *r = a->request;
        r->action=JUDAS_SCENE_PREVIEW;
        r->token=a->token;
        r->revision=a->revision;
        r->count=1;
        JudasObjectEdit *e=&r->edits[0];
        e->op=JUDAS_CREATE_EMPTY;
        e->id=a->next_id;
        e->length=4;
        memcpy(e->name,"Part",4);
        for (int i=0;i<3;i++) e->local.scale[i]=1;
    }
    return 1;
}
const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p = {JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Context",create,draw,free};
    return &p;
}
