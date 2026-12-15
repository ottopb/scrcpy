#ifndef SC_APP_HELPER_H
#define SC_APP_HELPER_H

#include "common.h"

#include <stdbool.h>
#include <stdint.h>
#include <SDL3/SDL_events.h>

#include "coords.h"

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
    SC_APP_COMMAND_SHOW,
    SC_APP_COMMAND_SHOW_KEY,
    SC_APP_COMMAND_HOLD,
};

struct sc_input_manager;
struct sc_screen;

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

// Quit (an SDL_EVENT_QUIT) when the parent process (Scrcpy.app) exits
void
sc_app_helper_watch_parent(void);

// With SCRCPY_APP_DEFER_SHOW=1, the window stays hidden (and is not rendered)
// and the audio is not played until Scrcpy.app writes "show" or "show key":
// the previous mirror still plays it (from any thread). Always false without
// Scrcpy.app
bool
sc_app_helper_defers_show(void);

// A frame was uploaded to the texture (and rendered unless the window is
// deferred): print "[scrcpy-app] frame WIDTHxHEIGHT" on the first one, then
// "[scrcpy-app] stats fps=N kbps=N skipped=N delay_ms=N" every second
void
sc_app_helper_on_frame(struct sc_screen *screen);

// The frame buffer dropped a frame
void
sc_app_helper_on_frame_skipped(void);

// A video packet of size bytes came from the socket (pts in microseconds,
// negative for a config packet)
void
sc_app_helper_on_video_packet(size_t size, int64_t pts);

// The stream ended (or Scrcpy.app wrote "hold": its link stalled): keep the
// window and the last picture (dimmed after 2.5 s) until scrcpy quits, and print "[scrcpy-app] disconnected", then
// "[scrcpy-app] closed" when its window closes or it is asked to quit. Return
// at once if no picture was shown.
void
sc_app_helper_hold(struct sc_screen *screen);

// Scrcpy.app saves one window frame for both orientations: when the requested
// size (width and height both set) has the other orientation than content,
// swap them (the same long edge), and return true
bool
sc_app_helper_reorient(struct sc_size content, uint16_t *width,
                       uint16_t *height);

// Keep the window's size within the usable bounds of its display, its top
// edge and center (after sc_app_helper_reorient())
void
sc_app_helper_fit_window(struct sc_screen *screen);

// Print "[scrcpy-app] <request>" and flush
void
sc_app_helper_print(const char *request);

#endif
