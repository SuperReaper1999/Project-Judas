#pragma once
#include <stdint.h>

// Linux editor ABI. All calls are synchronous on the UI thread. No exceptions
// may cross this boundary. The host owns the window and the borrowed UI table.
#ifdef __cplusplus
extern "C" {
#endif
#define JUDAS_EDITOR_PLUGIN_ABI 1u
typedef struct JudasPanelUI {
    void (*text)(const char *utf8);
    int (*button)(const char *label);
} JudasPanelUI;

// ABI 2 keeps the descriptor and ABI 1 UI prefix. Only ABI 2 callbacks
// may cast their UI argument to const JudasSelectionUI *. The strings and
// output slot are valid only for that invocation. No object handles escape.
#define JUDAS_EDITOR_SELECTION_ABI 2u
#define JUDAS_EDITOR_NAME_BYTES 200u
typedef struct JudasRenameRequest {
    uint64_t token; // copy selection_token to request one edit
    uint32_t length;
    char name[JUDAS_EDITOR_NAME_BYTES]; // UTF-8 bytes, no terminator required
} JudasRenameRequest;

typedef struct JudasSelectionUI {
    JudasPanelUI panel;
    const char *project_name; // null without a project
    const char *selected_name; // null unless one object is selected
    uint64_t selection_token; // zero when editing is unavailable
    JudasRenameRequest *rename;
} JudasSelectionUI;

// ABI 3 is an audio assignment panel, not a superset of ABI 2.
// A nonzero token binds one emitter to one Assets selection for this draw.
// Copy it into *apply to request the displayed change. No asset IDs or paths
// can be submitted by the plugin.
#define JUDAS_EDITOR_AUDIO_ABI 3u
typedef struct JudasAudioUI {
    JudasPanelUI panel;
    const char *emitter_name; // null if unsupported
    const char *current_clip; // project-relative display label or null
    const char *proposed_clip; // null unless a project audio clip is selected
    uint64_t assignment_token;
    uint64_t *apply;
} JudasAudioUI;

// ABI 4: one host-owned sphere drop. All view values are snapshots.
// Write at most one request during draw. No plugin code runs on a worker.
#define JUDAS_EDITOR_SIMULATION_ABI 4u
enum JudasDropState {
    JUDAS_DROP_IDLE, JUDAS_DROP_RUNNING, JUDAS_DROP_COMPLETE,
    JUDAS_DROP_CANCELLED, JUDAS_DROP_FAILED
};
enum JudasDropAction { JUDAS_DROP_NONE, JUDAS_DROP_START, JUDAS_DROP_CANCEL };
typedef struct JudasDropRequest {
    uint32_t action;
    uint32_t steps; // 1..1200 at 120 Hz
    float height;   // initial centre height, 0.25..20 metres
} JudasDropRequest;
typedef struct JudasSimulationUI {
    JudasPanelUI panel;
    uint32_t available;
    uint32_t state;
    uint32_t completed_steps;
    uint32_t total_steps;
    float final_height;
    float peak_downward_speed;
    const char *error;
    JudasDropRequest *request;
} JudasSimulationUI;
// ABI 5: one explicitly configured process per owner. The plugin cannot
// select an executable or send arbitrary data. All pointers expire on return.
#define JUDAS_EDITOR_PROCESS_ABI 5u
enum JudasProcessState {
    JUDAS_JOB_IDLE, JUDAS_JOB_RUNNING, JUDAS_JOB_PAUSING, JUDAS_JOB_PAUSED,
    JUDAS_JOB_CANCELLING, JUDAS_JOB_CANCELLED, JUDAS_JOB_DONE, JUDAS_JOB_FAILED
};
enum JudasProcessAction {
    JUDAS_JOB_NONE, JUDAS_JOB_START, JUDAS_JOB_RESTORE, JUDAS_JOB_PAUSE,
    JUDAS_JOB_RESUME, JUDAS_JOB_CANCEL
};
typedef struct JudasProcessUI {
    JudasPanelUI panel;
    uint32_t available, state, completed, total;
    double metric;
    const char *error;
    uint32_t *action;
} JudasProcessUI;


// ABI 6, scene service v1. Borrowed values expire when draw returns.
// Never retain pointers. Write only to request. IDs are scene-local.
#define JUDAS_EDITOR_AUTHOR_ABI 6u
#define JUDAS_SCENE_SERVICE_V1 1u
#define JUDAS_SCENE_BATCH 32u
#define JUDAS_SCENE_PAGE 64u
enum JudasSceneAction {
    JUDAS_SCENE_NONE, JUDAS_SCENE_PREVIEW, JUDAS_SCENE_APPLY,
    JUDAS_SCENE_DISCARD, JUDAS_SCENE_SELECT, JUDAS_SCENE_FRAME, JUDAS_SCENE_READ_PAGE, JUDAS_LIBRARY_PAGE,
    JUDAS_SCRIPT_READ, JUDAS_SCRIPT_CHECK, JUDAS_START_TASK
};
enum JudasSceneOp {
    JUDAS_CREATE_EMPTY = 1, JUDAS_CREATE_BOX, JUDAS_RENAME, JUDAS_SET_LOCAL,
    JUDAS_SET_PARENT, JUDAS_DUPLICATE, JUDAS_REMOVE, JUDAS_SET_COMPONENT
};
enum JudasSceneStatus {
    JUDAS_SCENE_IDLE, JUDAS_SCENE_READY, JUDAS_SCENE_DONE, JUDAS_SCENE_REJECTED, JUDAS_SCRIPT_CHECKING, JUDAS_TASK_RUNNING
};
typedef struct JudasLocalPose {
    float position[3], rotation_degrees[3], scale[3];
} JudasLocalPose;
typedef struct JudasObjectView {
    uint64_t id, parent;
    const char *name;
    JudasLocalPose local;
    uint32_t selected;
} JudasObjectView;
typedef struct JudasObjectEdit {
    uint32_t op, length;
    uint64_t id, parent; // create uses next_id, then next_id + 1, etc.
    char name[JUDAS_EDITOR_NAME_BYTES];
    JudasLocalPose local;
    float half_extents[3]; // visible box only, metres
} JudasObjectEdit;
typedef struct JudasSceneRequest {
    uint64_t token, revision, ticket, target;
    uint32_t action, count, offset;
    JudasObjectEdit edits[JUDAS_SCENE_BATCH];
} JudasSceneRequest;
typedef struct JudasAuthorUI {
    JudasPanelUI panel;
    uint32_t service, size;
    const char *project_name, *scene_name, *blocker, *message;
    uint64_t token, revision, next_id, selected_id, ticket;
    uint32_t total, offset, count, dirty, status;
    const JudasObjectView *objects;
    JudasSceneRequest *request;
} JudasAuthorUI;

// ABI 6 optional components v1. The original UI and request are unchanged.
// Test author->size >= sizeof(JudasComponentUI) before reading the suffix.
#define JUDAS_COMPONENT_SERVICE_V1 1u
enum JudasComponentKind {
    JUDAS_BOX_RENDER = 1, JUDAS_BOX_BODY = 2, JUDAS_POINT_LIGHT = 4,
    JUDAS_RENDER_CAMERA = 8, JUDAS_EMITTER = 16, JUDAS_MOTOR = 32,
    JUDAS_SCRIPT = 64, JUDAS_MATERIAL = 128, JUDAS_BOUND_UI = 256, // presence only
    // Optional v1 bits. Test writable before sending. Local Y in metres,
    // radius and straight half_height, plus mass and dynamic_body.
    JUDAS_CYLINDER_BODY = 512, JUDAS_CAPSULE_BODY = 1024
};
typedef struct JudasComponentEdit {
    uint32_t kind; // one bit per SET_COMPONENT operation
    float half_extents[3], color[3];
    uint32_t dynamic_body;
    float mass, intensity, range, fov, volume, radius, half_height;
    char asset[33]; // lowercase hex ID and terminator for material, emitter or script
} JudasComponentEdit;
typedef struct JudasComponentView {
    uint32_t present, writable, script_count;
    const char *reason, *material, *audio, *first_script;
    JudasComponentEdit values; // aggregate fields, use present to distinguish absence
    float collider_half_extents[3];
} JudasComponentView;
typedef struct JudasComponentUI {
    JudasAuthorUI author;
    uint32_t version;
    const JudasComponentView *rows; // aligned with author.objects
    JudasComponentEdit *edits; // aligned with request->edits
    uint32_t selected_asset_kind; // material, emitter, script or zero
    const char *selected_asset;
} JudasComponentUI;

// Optional ABI 6 suffix. Check author.size before casting. Borrow for this draw only.
#define JUDAS_PROJECT_SERVICE_V1 1u
enum JudasProjectOp {
    JUDAS_NEW_MATERIAL = 1, JUDAS_DRAFT_MATERIAL, JUDAS_PROJECT_ICON, JUDAS_START_CURRENT_SCENE, JUDAS_COPY_TEXTURE, JUDAS_OUTDOOR
};
enum JudasLibraryKind {
    JUDAS_LIBRARY_OTHER, JUDAS_LIBRARY_TEXTURE, JUDAS_LIBRARY_MATERIAL,
    JUDAS_LIBRARY_AUDIO, JUDAS_LIBRARY_SCRIPT
};
typedef struct JudasLibraryEntry {
    const char *id, *label;
    uint32_t kind, unavailable;
} JudasLibraryEntry;
typedef struct JudasProjectEdit {
    uint32_t op;
    char after[33]; // exclusive library page cursor, empty restarts
    char name[49]; // fresh folder, ASCII letters, digits, - or _
    char source[33]; // optional material to fork, required draft ID, or icon texture
    char texture[33]; // optional replacement base map, empty preserves
    float rgb[3], metallic, roughness;
} JudasProjectEdit;
typedef struct JudasProjectUI {
    JudasComponentUI components;
    uint32_t version, dirty, count, more;
    const char *startup, *icon, *selected, *result_id;
    const JudasLibraryEntry *assets;
    JudasProjectEdit *edit; // PREVIEW with zero scene edits, then ordinary APPLY
} JudasProjectUI;

// Optional ABI 6 source service. Check author.size and version before use.
// The host owns all memory. Copy the requested UTF-8 bytes into buffer during draw.
#define JUDAS_SCRIPT_SERVICE_V1 1u
#define JUDAS_SCRIPT_BYTES 65536u
typedef struct JudasScriptEdit {
    char id[33]; // READ first to revise an existing registered script
    char name[49]; // fresh folder for a new behaviour.js (empty id)
    uint32_t length;
    char *buffer;
} JudasScriptEdit;
typedef struct JudasScriptUI {
    JudasProjectUI project;
    uint32_t version;
    const char *source_id, *original, *proposed, *diagnostic;
    JudasScriptEdit *edit;
} JudasScriptUI;

// Optional ABI 6. One specialist operation per project PREVIEW (JUDAS_OUTDOOR).
#define JUDAS_OUTDOOR_SERVICE_V1 1u
enum JudasOutdoorKind { JUDAS_RAISE = 1, JUDAS_PLANET_HEIGHT, JUDAS_ROAD, JUDAS_POND, JUDAS_HUD, JUDAS_NAV_LINK };
typedef struct JudasOutdoorEdit {
    uint32_t kind, count; // road 2..16, convex pond 3..16, link 2, height 1, HUD 0
    uint64_t owner; // landscape, planet, or component owner. Zero for world-space road.
    float points[16][3]; // world XYZ (pond XZ), planet radial direction, link local XYZ
    float size, amount, level; // radius/rise, road width, pond bank/depth/level or link tolerance
    char ui_asset[33];
} JudasOutdoorEdit;
typedef struct JudasOutdoorUI {
    JudasScriptUI script;
    uint32_t version;
    JudasOutdoorEdit *edit;
} JudasOutdoorUI;

// Optional ABI 6 host tasks. Start on selected surface. Discard cancels.
// Only bake produces an Apply ticket. No executable, arguments or paths.
#define JUDAS_TASK_SERVICE_V1 1u
enum JudasTaskKind { JUDAS_CHECK_NAVIGATION=1, JUDAS_BAKE_NAVIGATION };
typedef struct JudasTaskUI {
    JudasOutdoorUI outdoor;
    uint32_t version, kind, completed, layers;
    uint32_t *start_kind;
} JudasTaskUI;

/* Optional ABI 6 suffixes. Check author.size and each service version.
   Zero while blocked. Compare for equality only, within this editor process. */
#define JUDAS_CONTEXT_SERVICE_V1 1u
typedef struct JudasContextUI {
    JudasTaskUI tasks;
    uint32_t version;
    uint64_t context_epoch;
} JudasContextUI;

#define JUDAS_TEXT_SERVICE_V1 1u
#define JUDAS_TEXT_CAPACITY 4096u
typedef struct JudasTextUI {
    JudasContextUI context;
    uint32_t version;
    /* Draw only. Unique label, caller buffer including NUL. -1 invalid, 0 unchanged, 1 edited. */
    int (*input_text)(const char *label, char *utf8, uint32_t capacity);
} JudasTextUI;

// Optional ABI 6 export. Called once on enable. A matching object can open
// the panel via the Inspector or palette. No draw callback runs in either.
typedef struct JudasInspectorTool {
    uint32_t version, required, writable;
} JudasInspectorTool;
const JudasInspectorTool *judas_editor_tool_v1(void);

typedef struct JudasEditorPlugin {
    uint32_t abi;
    uint32_t size;
    const char *title;
    void *(*create)(void); // null on failure, otherwise owned by destroy
    int (*draw)(void *instance, const JudasPanelUI *ui); // zero disables the plugin
    void (*destroy)(void *instance);
} JudasEditorPlugin;

// Export this symbol. The returned descriptor stays valid until unload.
const JudasEditorPlugin *judas_editor_plugin(void);
#ifdef __cplusplus
}
#endif
