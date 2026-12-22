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
