// Deliberately inject conflicts only in the disposable test fixture.
#include "JudasEditorPlugin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *create(void) { return calloc(1,sizeof(unsigned)); }
static const char key[]="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
static int draw(void *instance,const JudasPanelUI *panel) {
    const JudasScriptUI *s=(const JudasScriptUI *)panel;
    const JudasAuthorUI *a=&s->project.components.author;
    if (a->size<sizeof(*s) || !a->token || !getenv("LIFT_CONTROL_FIXTURE")) return 0;
    if (a->status==JUDAS_SCRIPT_CHECKING) return 1;
    unsigned step=(*(unsigned *)instance)++;
    JudasSceneRequest *r=a->request;
    JudasScriptEdit *e=s->edit;
    r->token=a->token;
    r->revision=a->revision;
    if (step>=1 && step<=4) {
        fprintf(stderr,"refusal %u %s %s\n",step,a->message,s->diagnostic);
        if (a->status!=JUDAS_SCENE_REJECTED || a->ticket) return 0;
        if ((step==3 || step==4) && !*s->diagnostic) return 0;
    }
    if (step==4 || step==8) {
        strcpy(e->id,key);
        r->action=JUDAS_SCRIPT_READ;
        if (step==8) {
            if (a->status!=JUDAS_SCENE_REJECTED) return 0;
            fprintf(stderr,"stale apply rejected %s\n",a->message);
        }
        return 1;
    }
    if (step==5) {
        if (a->status!=JUDAS_SCENE_DONE || !*s->original) return 0;
        FILE *f=fopen("Assets/old.js","ab");
        if (!f || fputs("// newer\n",f)<0 || fclose(f)) return 0;
    }
    if (step==6) {
        if (a->status!=JUDAS_SCENE_REJECTED) return 0;
        fprintf(stderr,"stale read rejected %s\n",a->message);
    }
    if (step==7) {
        if (!a->ticket) return 0;
        FILE *f=fopen("Assets/old.js.judasmeta","ab");
        if (!f || fputc('\n',f)==EOF || fclose(f)) return 0;
        r->action=JUDAS_SCENE_APPLY;
        r->ticket=a->ticket;
        return 1;
    }
    if (step>8) return 1;
    r->action=JUDAS_SCRIPT_CHECK;
    if (step==5) strcpy(e->id,key);
    else strcpy(e->name,step==0 ? "../escape" : "Invalid");
    const char *code=step==2 ? "export default class {" :
        step==3 ? "import {x} from './missing.js'; export default class { start(){x();} }" :
        "export default class { start() { throw new Error('must not execute'); } }";
    strcpy(e->buffer,code);
    e->length=step==1 ? JUDAS_SCRIPT_BYTES+1 : (unsigned)strlen(code);
    return 1;
}
const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p={JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Script controls",create,draw,free};
    return &p;
}
