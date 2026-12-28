// ABI 6 project service. Only the host opens files or mints identities.
#include "JudasEditorPlugin.h"
#include <stdlib.h>
#include <string.h>

static void *create(void) { return calloc(1,1); }

static int draw(void *instance, const JudasPanelUI *panel) {
    (void)instance;
    const JudasAuthorUI *a=(const JudasAuthorUI *)panel;
    const JudasProjectUI *p=(const JudasProjectUI *)panel;
    if (a->size<sizeof(*p) || p->version!=JUDAS_PROJECT_SERVICE_V1) {
        panel->text("Requires project service v1.");
        return 1;
    }
    panel->text(a->project_name ? a->project_name : "Open a project.");
    panel->text(a->message);
    if (!a->token) { panel->text(a->blocker); return 1; }
    JudasSceneRequest *r=a->request;
    r->token=a->token;
    r->revision=a->revision;
    if (a->ticket) {
        if (panel->button("Apply preview")) { r->action=JUDAS_SCENE_APPLY; r->ticket=a->ticket; }
        else if (panel->button("Discard")) r->action=JUDAS_SCENE_DISCARD;
        return 1;
    }
    JudasProjectEdit *e=p->edit;
    e->rgb[0]=.15f; e->rgb[1]=.65f; e->rgb[2]=.75f; e->roughness=.35f;
    if (panel->button("Preview startup scene")) e->op=JUDAS_START_CURRENT_SCENE;
    const JudasLibraryEntry *chosen=NULL;
    for (unsigned i=0;i<p->count;++i)
        if (p->selected && !strcmp(p->selected,p->assets[i].id)) chosen=&p->assets[i];
    if (chosen && !chosen->unavailable && strlen(chosen->id)==32) {
        panel->text(chosen->label);
        if (chosen->kind==JUDAS_LIBRARY_TEXTURE) {
            if (panel->button("Preview game icon")) {
                e->op=JUDAS_PROJECT_ICON;
                strcpy(e->source,chosen->id);
            } else if (panel->button("Preview texture copy")) {
                e->op=JUDAS_COPY_TEXTURE;
                strcpy(e->source,chosen->id);
                strcpy(e->name,"Swatch");
            } else if (panel->button("Preview Lagoon material")) {
                e->op=JUDAS_NEW_MATERIAL;
                strcpy(e->name,"Lagoon");
                strcpy(e->texture,chosen->id);
            }
        }
        if (chosen->kind==JUDAS_LIBRARY_MATERIAL) {
            if (panel->button("Preview copper copy")) {
                e->op=JUDAS_NEW_MATERIAL;
                strcpy(e->name,"Copper");
                strcpy(e->source,chosen->id);
                e->metallic=.8f;
                e->rgb[0]=.85f; e->rgb[1]=.4f; e->rgb[2]=.18f;
            } else if (panel->button("Preview shared teal draft")) {
                e->op=JUDAS_DRAFT_MATERIAL;
                strcpy(e->source,chosen->id);
            } else if (a->selected_id && panel->button("Preview box assignment")) {
                r->count=1;
                r->edits[0].id=a->selected_id;
                r->edits[0].op=JUDAS_SET_COMPONENT;
                p->components.edits[0].kind=JUDAS_MATERIAL;
                strcpy(p->components.edits[0].asset,chosen->id);
                r->action=JUDAS_SCENE_PREVIEW;
            }
        }
    } else panel->text("Select a local texture or material in Assets on this page.");
    if (e->op) r->action=JUDAS_SCENE_PREVIEW;
    if (p->more && panel->button("Next assets")) {
        strcpy(e->after,p->assets[p->count-1].id);
        r->action=JUDAS_LIBRARY_PAGE;
    } else if (panel->button("First assets")) r->action=JUDAS_LIBRARY_PAGE;
    return 1;
}

const JudasEditorPlugin *judas_editor_plugin(void) {
    static const JudasEditorPlugin p={JUDAS_EDITOR_AUTHOR_ABI,sizeof(p),"Palette",create,draw,free};
    return &p;
}
