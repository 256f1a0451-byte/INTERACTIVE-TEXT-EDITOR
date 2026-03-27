#ifndef VERSION_UI_H
#define VERSION_UI_H

#include <ncurses.h>
#include <stddef.h>
#include <stdint.h>

/* Forward declarations */
typedef struct ClientNetState ClientNetState;

/**
 * VersionEntry - Metadata for one saved document version.
 */
typedef struct {
    uint64_t lamport_ts;
    char     label[41];        /* max 40 chars + null terminator */
    size_t   size_bytes;
} VersionEntry;

/**
 * VersionUIState - State for the version history overlay panel.
 *
 * The panel consists of two windows:
 * - Left: list of versions (40% of width)
 * - Right: preview of selected version (60% of width)
 */
typedef struct {
    VersionEntry entries[50];
    int          count;        /* number of versions loaded */
    int          selected;     /* currently highlighted index */
    int          scroll;       /* scroll offset in list */
    int          visible;      /* 1 if panel is open, 0 if closed */
    WINDOW      *list_win;     /* left side list window */
    WINDOW      *preview_win;  /* right side preview window */
} VersionUIState;

/**
 * vui_init - Initialize the version UI state and create overlay windows.
 *
 * @vui: Pointer to VersionUIState to initialize.
 *
 * Returns 0 on success, -1 on failure.
 */
int vui_init(VersionUIState *vui);

/**
 * vui_destroy - Cleanup and delete overlay windows.
 *
 * @vui: Pointer to VersionUIState.
 */
void vui_destroy(VersionUIState *vui);

/**
 * vui_open - Open the version history panel and fetch version list from server.
 *
 * Sends MSG_VERSION_LIST to server and waits for MSG_VERSION_LIST_R response.
 * Populates entries[] and renders the panel.
 *
 * @vui: Pointer to VersionUIState.
 * @net: Pointer to ClientNetState for network operations.
 *
 * Returns 0 on success, -1 on error.
 */
int vui_open(VersionUIState *vui, ClientNetState *net);

/**
 * vui_close - Close the version history panel.
 *
 * @vui: Pointer to VersionUIState.
 */
void vui_close(VersionUIState *vui);

/**
 * vui_handle_input - Process keyboard input in version history panel.
 *
 * Handles: KEY_UP/KEY_DOWN (navigation), 'R' (revert), ESC/'q' (close),
 * KEY_ENTER (confirm preview).
 *
 * @vui: Pointer to VersionUIState.
 * @key: The keystroke code from ncurses getch().
 * @net: Pointer to ClientNetState for network operations.
 */
void vui_handle_input(VersionUIState *vui, int key, ClientNetState *net);

/**
 * vui_render - Render the entire version history panel.
 *
 * Updates both list_win and preview_win.
 *
 * @vui: Pointer to VersionUIState.
 */
void vui_render(VersionUIState *vui);

/**
 * vui_render_list - Render the version list on the left window.
 *
 * @vui: Pointer to VersionUIState.
 */
void vui_render_list(VersionUIState *vui);

/**
 * vui_render_preview - Render preview of the selected version.
 *
 * @vui: Pointer to VersionUIState.
 */
void vui_render_preview(VersionUIState *vui);

#endif /* VERSION_UI_H */
