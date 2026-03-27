/* version_ui.h — Version history panel overlay declarations: list versions,
 *                arrow-key navigation, read-only preview pane, revert confirm.
 *                Ctrl+H opens panel. See CLAUDE.md Section 2 R2. */

#ifndef VERSION_UI_H
#define VERSION_UI_H

#include "net_client.h"
#include <ncurses.h>
#include <stdint.h>
#include <time.h>

/* ── Constants ────────────────────────────────────────────────────────────── */
#define VUI_MAX_ENTRIES     50    /* max versions to display                  */
#define VUI_PREVIEW_LINES   20    /* lines to show in preview pane            */
#define VUI_LIST_WIDTH_PCT  40    /* list pane width percentage               */

/* ── VersionEntryUI — client-side version entry for display ───────────────── */
typedef struct {
    uint64_t lamport_ts;          /* Lamport timestamp at save time           */
    char     label[41];           /* user-provided label (or "auto")          */
    char     author[64];          /* username who triggered save              */
    time_t   saved_at;            /* wall-clock time of save                  */
    size_t   size_bytes;          /* snapshot file size                       */
    int      index;               /* server-side index for revert request     */
} VersionEntryUI;

/* ── VersionUIState — state for the version history overlay panel ─────────── */
typedef struct {
    VersionEntryUI  entries[VUI_MAX_ENTRIES]; /* version list from server     */
    int             count;                    /* number of entries            */
    int             selected;                 /* currently selected index     */
    int             scroll;                   /* scroll offset for list       */
    int             visible;                  /* 1 if panel is open           */
    int             confirming;               /* 1 if showing revert confirm  */
    WINDOW         *panel_win;                /* left pane: version list      */
    WINDOW         *preview_win;              /* right pane: document preview */
    char            preview_text[4096];       /* cached preview content       */
    int             preview_loaded;           /* 1 if preview is cached       */
} VersionUIState;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * vui_init - Initialise the version UI state and create overlay windows.
 *
 * Creates two overlay windows: list panel (left 40%) and preview panel (right 60%).
 * Both windows have box() borders.
 *
 * @vui: Uninitialised VersionUIState.
 *
 * Returns 0 on success, -1 on window creation failure.
 */
int vui_init(VersionUIState *vui);

/**
 * vui_open - Open the version history panel and fetch version list.
 *
 * Sends MSG_VERSION_LIST to server and waits for MSG_VERSION_LIST_R response.
 * Populates entries[] with version metadata. Sets visible = 1 and renders.
 *
 * @vui: Initialised VersionUIState.
 * @net: Client network state for server communication.
 *
 * Returns 0 on success, -1 on network failure.
 */
int vui_open(VersionUIState *vui, ClientNetState *net);

/**
 * vui_close - Close the version history panel.
 *
 * Sets visible = 0, clears windows.
 *
 * @vui: VersionUIState to close.
 */
void vui_close(VersionUIState *vui);

/**
 * vui_handle_input - Handle keyboard input while panel is open.
 *
 * KEY_UP/KEY_DOWN: navigate version list.
 * 'R' or KEY_F(5): initiate revert with confirmation.
 * 'y' (during confirm): send MSG_VERSION_REVERT, close panel.
 * 'n' or ESC (during confirm): cancel revert.
 * ESC or 'q': close panel.
 *
 * @vui: VersionUIState.
 * @key: Key code from wgetch().
 * @net: Client network state for sending revert request.
 *
 * Returns 1 if panel is still open, 0 if closed.
 */
int vui_handle_input(VersionUIState *vui, int key, ClientNetState *net);

/**
 * vui_render - Render the version list panel.
 *
 * Displays version list in left window with format:
 *   "  N. [YYYY-MM-DD HH:MM:SS] label (size KB)"
 * Selected entry highlighted with A_REVERSE.
 *
 * @vui: VersionUIState with populated entries.
 */
void vui_render(VersionUIState *vui);

/**
 * vui_render_preview - Render preview of selected version in right pane.
 *
 * Fetches snapshot content if not cached and displays first VUI_PREVIEW_LINES
 * lines in the preview window. Shows "[Read-only preview]" header.
 *
 * @vui: VersionUIState.
 * @net: Client network state for fetching preview.
 */
void vui_render_preview(VersionUIState *vui, ClientNetState *net);

/**
 * vui_destroy - Destroy windows and free resources.
 *
 * @vui: VersionUIState to destroy.
 */
void vui_destroy(VersionUIState *vui);

/**
 * vui_is_visible - Check if the version panel is currently visible.
 *
 * @vui: VersionUIState to check.
 *
 * Returns 1 if visible, 0 if hidden.
 */
int vui_is_visible(VersionUIState *vui);

#endif /* VERSION_UI_H */
