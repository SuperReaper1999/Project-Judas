// Test only. Simulate an independent writer in the generated fixture directory.
#include "JudasEditorPlugin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void *create(void) { return calloc(1,sizeof(unsigned)); }
static int draw(void *instance,const JudasPanelUI *panel) {
    const JudasProjectUI *p=(const JudasProjectUI *)panel;
    const JudasAuthorUI *a=&p->components.author;
    if (a->size<sizeof(*p) || !a->token || !getenv("PALETTE_CONTROL_FIXTURE")) return 0;
    JudasSceneRequest *r=a->request;
    JudasProjectEdit *e=p->edit;
    unsigned step=(*(unsigned *)instance)++;
    r->token=a->token;
    r->revision=a->revision;
    if (step>=11) return 1;
    if (step==1 || step==3 || step==5 || step==7) {
        if (!a->ticket || a->status!=JUDAS_SCENE_READY) return 0;
        if (step==1) {
            if (mkdir("Assets/Occupied",0700)) return 0;
        } else {
            FILE *f=fopen(step==3 ? "Assets/checker.png.judasmeta" :
                          step==5 ? "Assets/checker.png" : "Palette.judasproj","ab");
            if (!f || fputc('\n',f)==EOF || fclose(f)) return 0;
        }
        r->action=JUDAS_SCENE_APPLY;
        r->ticket=a->ticket;
        return 1;
    }
    if (step && (a->ticket || a->status!=JUDAS_SCENE_REJECTED)) return 0;
    if (step) fprintf(stderr,"rejected %u %s\n",step,a->message);
    if (step==10) { fprintf(stderr,"project conflict controls passed\n"); return 1; }
    e->op=step==6 ? JUDAS_PROJECT_ICON : JUDAS_NEW_MATERIAL;
    strcpy(e->name,step==0 ? "Occupied" : step==8 ? "../escape" : "Rejected");
    strcpy(step==6 ? e->source : e->texture,"90f012428aa76e581fea5669b52d3c83");
    if (step==9) e->roughness=2;
    r->action=JUDAS_SCENE_PREVIEW;
    return 1;
}
const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p={JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Palette controls",create,draw,free};
    return &p;
}
