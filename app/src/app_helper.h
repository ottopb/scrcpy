#ifndef SC_APP_HELPER_H
#define SC_APP_HELPER_H

#include "common.h"

#include <stdbool.h>
#include <stdint.h>
#include <SDL3/SDL_events.h>

// As a helper of Scrcpy.app (macOS, SCRCPY_APP_HELPER=1), scrcpy has no menu
// bar, but the user sees its window as the window of Scrcpy.app: it handles
// the shortcuts of the app's menus (whatever --shortcut-mod), runs the
// commands Scrcpy.app writes on stdin (one per line), and prints lines that
// start with "[scrcpy-app] " for Scrcpy.app to read on stdout.

enum sc_app_command {
    SC_APP_COMMAND_NONE,
    // A shortcut that does nothing (instead of scrcpy's own)
    SC_APP_COMMAND_IGNORE,
    SC_APP_COMMAND_QUIT,
    SC_APP_COMMAND_HIDE,
    SC_APP_COMMAND_SETTINGS,
    SC_APP_COMMAND_HOME,
    SC_APP_COMMAND_BACK,
    SC_APP_COMMAND_APP_SWITCH,
    SC_APP_COMMAND_POWER,
    SC_APP_COMMAND_VOLUME_UP,
    SC_APP_COMMAND_VOLUME_DOWN,
    SC_APP_COMMAND_ROTATE,
    SC_APP_COMMAND_NOTIFICATIONS,
    SC_APP_COMMAND_PASTE,
    SC_APP_COMMAND_COPY,
    SC_APP_COMMAND_CUT,
    SC_APP_COMMAND_ACTUAL_SIZE,
    SC_APP_COMMAND_FIT,
    SC_APP_COMMAND_FULLSCREEN,
    SC_APP_COMMAND_ALWAYS_ON_TOP_ON,
    SC_APP_COMMAND_ALWAYS_ON_TOP_OFF,
    SC_APP_COMMAND_BORDERLESS_ON,
    SC_APP_COMMAND_BORDERLESS_OFF,
    SC_APP_COMMAND_SCREEN_ON,
    SC_APP_COMMAND_SCREEN_OFF,
    SC_APP_COMMAND_ACTIVATE_APP,
    SC_APP_COMMAND_MINIMIZE,
    SC_APP_COMMAND_RESTORE,
    SC_APP_COMMAND_LARGER,
    SC_APP_COMMAND_SMALLER,
    SC_APP_COMMAND_ZOOM,
};

struct sc_input_manager;

// Read the commands on stdin, and run each on the main thread with
// sc_app_helper_run()
void
sc_app_helper_start(struct sc_input_manager *im);

// Run a command: the window and app commands here, the device commands with
// sc_input_manager_run_app_command()
void
sc_app_helper_run(struct sc_input_manager *im, enum sc_app_command command);

// The command of a shortcut key, or SC_APP_COMMAND_NONE
enum sc_app_command
sc_app_helper_command_for_key(const SDL_KeyboardEvent *event, uint16_t mod);

// Print "[scrcpy-app] shown" when the window first shows, "[scrcpy-app]
// minimized on" or "off" when that changed, the window frame ("[scrcpy-app]
// window X Y WIDTH HEIGHT", in the coordinates of --window-x and its
// siblings) after it moved or was resized, and "[scrcpy-app] fullscreen on"
// or "off" when that changed
void
sc_app_helper_handle_event(SDL_Window *window, const SDL_Event *event);

// Print "[scrcpy-app] scid XXXXXXXX", the id of this run's server on the
// device (scid=XXXXXXXX in its command line): over TCP, the server may not
// see the client close its sockets, and keeps running; Scrcpy.app ends it
void
sc_app_helper_print_scid(uint32_t scid);

// Print "[scrcpy-app] <request>" and flush
void
sc_app_helper_print(const char *request);

#endif
