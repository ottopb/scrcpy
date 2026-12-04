#include "app_helper.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "events.h"
#include "input_manager.h"
#include "screen.h"
#include "util/log.h"
#include "util/macos_app_helper.h"
#include "util/thread.h"

struct key_command {
    SDL_Keycode key;
    enum sc_app_command command;
};

// By the character the key types, Shift included: Cmd+Shift+h types 'H'
static const struct key_command key_commands[] = {
    {SDLK_Q, SC_APP_COMMAND_QUIT},
    {SDLK_W, SC_APP_COMMAND_QUIT}, // close the window
    {SDLK_H, SC_APP_COMMAND_HIDE},
    {SDLK_M, SC_APP_COMMAND_MINIMIZE},
    {SDLK_COMMA, SC_APP_COMMAND_SETTINGS},
    // As in iPhone Mirroring
    {SDLK_1, SC_APP_COMMAND_HOME},
    {SDLK_2, SC_APP_COMMAND_APP_SWITCH},
    {SDLK_3, SC_APP_COMMAND_NOTIFICATIONS},
    {SDLK_B, SC_APP_COMMAND_BACK},
    // Power has no shortcut: Cmd+p must not turn the phone off by mistake
    {SDLK_P, SC_APP_COMMAND_IGNORE},
    {SDLK_UP, SC_APP_COMMAND_VOLUME_UP},
    {SDLK_DOWN, SC_APP_COMMAND_VOLUME_DOWN},
    {SDLK_R, SC_APP_COMMAND_ROTATE},
    {SDLK_0, SC_APP_COMMAND_ACTUAL_SIZE},
    {SDLK_9, SC_APP_COMMAND_FIT},
    // As in iPhone Mirroring: Cmd+'+' (or Cmd+'=') and Cmd+'-'
    {SDLK_PLUS, SC_APP_COMMAND_LARGER},
    {SDLK_EQUALS, SC_APP_COMMAND_LARGER},
    {SDLK_MINUS, SC_APP_COMMAND_SMALLER},
    {SDLK_KP_PLUS, SC_APP_COMMAND_LARGER},
    {SDLK_KP_MINUS, SC_APP_COMMAND_SMALLER},
};

struct line_command {
    const char *line;
    enum sc_app_command command;
};

static const struct line_command line_commands[] = {
    // SDL handles SIGTERM only on its next event, which an idle mirror
    // (the phone screen off) may not get
    {"quit", SC_APP_COMMAND_QUIT},
    {"home", SC_APP_COMMAND_HOME},
    {"back", SC_APP_COMMAND_BACK},
    {"app-switch", SC_APP_COMMAND_APP_SWITCH},
    {"power", SC_APP_COMMAND_POWER},
    {"volume-up", SC_APP_COMMAND_VOLUME_UP},
    {"volume-down", SC_APP_COMMAND_VOLUME_DOWN},
    {"rotate", SC_APP_COMMAND_ROTATE},
    {"notifications", SC_APP_COMMAND_NOTIFICATIONS},
    {"paste", SC_APP_COMMAND_PASTE},
    {"copy", SC_APP_COMMAND_COPY},
    {"cut", SC_APP_COMMAND_CUT},
    {"actual-size", SC_APP_COMMAND_ACTUAL_SIZE},
    {"fit", SC_APP_COMMAND_FIT},
    {"fullscreen", SC_APP_COMMAND_FULLSCREEN},
    {"always-on-top on", SC_APP_COMMAND_ALWAYS_ON_TOP_ON},
    {"always-on-top off", SC_APP_COMMAND_ALWAYS_ON_TOP_OFF},
    {"window-borderless on", SC_APP_COMMAND_BORDERLESS_ON},
    {"window-borderless off", SC_APP_COMMAND_BORDERLESS_OFF},
    {"screen on", SC_APP_COMMAND_SCREEN_ON},
    {"screen off", SC_APP_COMMAND_SCREEN_OFF},
    {"activate-app", SC_APP_COMMAND_ACTIVATE_APP},
    {"minimize", SC_APP_COMMAND_MINIMIZE},
    // Un-minimize: the window comes back when Scrcpy.app brings it forward
    {"restore", SC_APP_COMMAND_RESTORE},
    {"larger", SC_APP_COMMAND_LARGER},
    {"smaller", SC_APP_COMMAND_SMALLER},
    // The window menu's Zoom: the largest window on the screen, and back
    {"zoom", SC_APP_COMMAND_ZOOM},
};

static struct sc_input_manager *app_im;

// Each step of Larger and Smaller scales the window by this factor
#define SCALE_STEP 1.15f
// Smaller stops at this width (in points)
#define MIN_WIDTH 160

// Zoom's frame, and the one before it, to zoom back to
static SDL_Rect zoomed;
static SDL_Rect unzoomed;

static void *
get_nswindow(SDL_Window *window) {
    return SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                  SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
}

// Through AppKit, like set_frame(): SDL learns of the new frame later
static bool
get_frame(SDL_Window *window, SDL_Rect *frame) {
    void *nswindow = get_nswindow(window);
    return nswindow && sc_macos_app_helper_get_frame(nswindow, &frame->x,
                                                     &frame->y, &frame->w,
                                                     &frame->h);
}

// Through AppKit: SDL sets no size on a window that AppKit considers zoomed,
// which a window as tall as the screen (or within about 10 points) is
static void
set_frame(SDL_Window *window, const SDL_Rect *frame) {
    void *nswindow = get_nswindow(window);
    if (nswindow) {
        sc_macos_app_helper_set_frame(nswindow, frame->x, frame->y, frame->w,
                                      frame->h);
    }
}

// Print the frame of a window that is not full screen, minimized or hidden
static void
print_frame(SDL_Window *window) {
    SDL_WindowFlags flags = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED
                          | SDL_WINDOW_HIDDEN;
    if (SDL_GetWindowFlags(window) & flags) {
        return;
    }
    SDL_Rect frame;
    if (get_frame(window, &frame)) {
        printf("[scrcpy-app] window %d %d %d %d\n", frame.x, frame.y, frame.w,
               frame.h);
        fflush(stdout);
    }
}

// Resize the window to width (keeping the picture's aspect ratio), within the
// usable bounds of its display; keep its center, or with top, its top edge
static void
set_window_width(struct sc_screen *screen, float width, bool top) {
    SDL_Window *window = screen->window;
    struct sc_size content = screen->content_size;
    SDL_Rect usable;
    SDL_Rect frame;
    if (!content.width || !content.height
            || !SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window),
                                           &usable)
            || !get_frame(window, &frame)) {
        return;
    }
    // The title bar, above the window's position (SDL_GetWindowBordersSize()
    // is not implemented on macOS)
    int title = sc_macos_app_helper_title_bar_height(get_nswindow(window));
    float ratio = (float) content.width / content.height;
    float max_width = MIN(usable.w, (usable.h - title) * ratio);
    width = MAX(MIN(width, max_width), MIN(MIN_WIDTH, max_width));
    int new_w = (int) (width + 0.5f);
    int new_h = (int) (width / ratio + 0.5f);
    int new_x = frame.x + (frame.w - new_w) / 2;
    int new_y = top ? frame.y : frame.y + (frame.h - new_h) / 2;
    SDL_Rect new_frame = {
        .x = MAX(usable.x, MIN(new_x, usable.x + usable.w - new_w)),
        .y = MAX(usable.y + title, MIN(new_y, usable.y + usable.h - new_h)),
        .w = new_w,
        .h = new_h,
    };
    set_frame(window, &new_frame);
}

// Like a Mac window's Zoom: the largest window on the screen, and back to the
// frame before, unless it moved or was resized since
static void
zoom(struct sc_screen *screen) {
    SDL_Window *window = screen->window;
    SDL_Rect now;
    if (!get_frame(window, &now)) {
        return;
    }
    if (SDL_RectsEqual(&now, &zoomed)) {
        set_frame(window, &unzoomed);
        zoomed = (SDL_Rect) {0};
        return;
    }
    set_window_width(screen, (float) INT32_MAX, true);
    unzoomed = now;
    get_frame(window, &zoomed);
}

void
sc_app_helper_run(struct sc_input_manager *im, enum sc_app_command command) {
    struct sc_screen *screen = im->screen;
    SDL_Window *window = screen->window;
    switch (command) {
        case SC_APP_COMMAND_IGNORE:
            return;
        case SC_APP_COMMAND_QUIT:
            sc_push_event(SDL_EVENT_QUIT);
            return;
        case SC_APP_COMMAND_HIDE:
            sc_app_helper_print("hide");
            return;
        case SC_APP_COMMAND_SETTINGS:
            // Scrcpy.app cannot take the activation from scrcpy: hand it over,
            // so that the settings window opens in front, with the keyboard
            sc_macos_app_helper_activate_parent();
            sc_app_helper_print("settings");
            return;
        case SC_APP_COMMAND_ACTIVATE_APP:
            sc_macos_app_helper_activate_parent();
            return;
        case SC_APP_COMMAND_MINIMIZE:
            SDL_MinimizeWindow(window);
            return;
        case SC_APP_COMMAND_RESTORE:
            if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
                SDL_RestoreWindow(window);
            }
            return;
        case SC_APP_COMMAND_ALWAYS_ON_TOP_ON:
        case SC_APP_COMMAND_ALWAYS_ON_TOP_OFF:
            SDL_SetWindowAlwaysOnTop(window,
                                command == SC_APP_COMMAND_ALWAYS_ON_TOP_ON);
            return;
        case SC_APP_COMMAND_BORDERLESS_ON:
        case SC_APP_COMMAND_BORDERLESS_OFF:
            SDL_SetWindowBordered(window,
                                  command == SC_APP_COMMAND_BORDERLESS_OFF);
            return;
        case SC_APP_COMMAND_ACTUAL_SIZE:
        case SC_APP_COMMAND_FIT:
            if (screen->video) {
                if (command == SC_APP_COMMAND_FIT) {
                    sc_screen_resize_to_fit(screen);
                } else {
                    sc_screen_resize_to_pixel_perfect(screen);
                }
                // The new frame, for Scrcpy.app to reopen the window there
                SDL_SyncWindow(window);
                print_frame(window);
            }
            return;
        case SC_APP_COMMAND_LARGER:
        case SC_APP_COMMAND_SMALLER:
        case SC_APP_COMMAND_ZOOM:
            if (screen->video && !(SDL_GetWindowFlags(window)
                    & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED))) {
                if (command == SC_APP_COMMAND_ZOOM) {
                    zoom(screen);
                } else {
                    SDL_Rect frame;
                    if (!get_frame(window, &frame)) {
                        return;
                    }
                    set_window_width(screen, command == SC_APP_COMMAND_LARGER
                                           ? frame.w * SCALE_STEP
                                           : frame.w / SCALE_STEP,
                                     false);
                }
                SDL_SyncWindow(window);
                print_frame(window);
            }
            return;
        case SC_APP_COMMAND_FULLSCREEN:
            if (screen->video) {
                sc_screen_toggle_fullscreen(screen);
            }
            return;
        default:
            sc_input_manager_run_app_command(im, command);
            return;
    }
}

static void
run_command(void *userdata) {
    enum sc_app_command command = (enum sc_app_command) (intptr_t) userdata;
    sc_app_helper_run(app_im, command);
}

static int
read_commands(void *userdata) {
    (void) userdata;
    char line[256];
    while (fgets(line, sizeof(line), stdin)) {
        line[strcspn(line, "\r\n")] = '\0';
        enum sc_app_command command = SC_APP_COMMAND_NONE;
        for (size_t i = 0; i < ARRAY_LEN(line_commands); ++i) {
            if (!strcmp(line, line_commands[i].line)) {
                command = line_commands[i].command;
                break;
            }
        }
        if (command == SC_APP_COMMAND_NONE) {
            LOGW("Unknown Scrcpy.app command: %s", line);
            continue;
        }
        sc_run_on_main_thread(run_command, (void *) (intptr_t) command, false);
    }
    return 0;
}

void
sc_app_helper_start(struct sc_input_manager *im) {
    app_im = im;
    sc_thread thread;
    if (!sc_thread_create(&thread, read_commands, "scrcpy-app", NULL)) {
        LOGW("Could not read Scrcpy.app commands");
        return;
    }
    // It blocks on stdin until scrcpy exits
    SDL_DetachThread(thread.thread);
}

static enum sc_app_command
find_key(SDL_Keycode key) {
    for (size_t i = 0; i < ARRAY_LEN(key_commands); ++i) {
        if (key_commands[i].key == key) {
            return key_commands[i].command;
        }
    }
    return SC_APP_COMMAND_NONE;
}

static SDL_Keycode
with_shift(SDL_Keycode key, bool shift) {
    return shift && key >= SDLK_A && key <= SDLK_Z ? key - SDLK_A + 'A' : key;
}

// The key at this position on a US keyboard
static SDL_Keycode
us_key(SDL_Scancode scancode) {
    if (scancode >= SDL_SCANCODE_A && scancode <= SDL_SCANCODE_Z) {
        return SDLK_A + (scancode - SDL_SCANCODE_A);
    }
    if (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_9) {
        return SDLK_1 + (scancode - SDL_SCANCODE_1);
    }
    return scancode == SDL_SCANCODE_0 ? SDLK_0
         : scancode == SDL_SCANCODE_COMMA ? SDLK_COMMA
         : scancode == SDL_SCANCODE_EQUALS ? SDLK_EQUALS
         : scancode == SDL_SCANCODE_MINUS ? SDLK_MINUS
         : SDLK_UNKNOWN;
}

// Like a Mac app, match the character the key types, Shift included (on a
// layout where ',' is Shift+'.', Cmd+Shift+'.' opens the settings). Then
// match event->key, a Latin letter on non-Latin layouts, then the key at the
// US position (on a layout where that key types ':', Cmd+that key opens the
// settings), unless the key types a Latin letter: on AZERTY, Cmd+a (the US q
// key) must not quit.
enum sc_app_command
sc_app_helper_command_for_key(const SDL_KeyboardEvent *event, uint16_t mod) {
    if (!(mod & SDL_KMOD_GUI) || (mod & SDL_KMOD_ALT)) {
        return SC_APP_COMMAND_NONE;
    }

    bool shift = mod & SDL_KMOD_SHIFT;
    if (mod & SDL_KMOD_CTRL) {
        // Ctrl+Cmd+f: full screen, as in every Mac app
        return event->key == SDLK_F && !shift ? SC_APP_COMMAND_FULLSCREEN
                                              : SC_APP_COMMAND_NONE;
    }

    // event->key ignores Shift; this is the character typed, with Shift
    SDL_Keycode typed = SDL_GetKeyFromScancode(event->scancode,
                                               shift ? SDL_KMOD_SHIFT
                                                     : SDL_KMOD_NONE,
                                               false);
    if (shift && (typed & SDLK_SCANCODE_MASK)) {
        // Cmd+Shift+an arrow stays scrcpy's (flip)
        return SC_APP_COMMAND_NONE;
    }
    enum sc_app_command command = find_key(typed);
    if (command == SC_APP_COMMAND_NONE) {
        command = find_key(with_shift(event->key, shift));
    }
    bool letter = event->key >= SDLK_A && event->key <= SDLK_Z;
    if (command == SC_APP_COMMAND_NONE && !letter) {
        command = find_key(with_shift(us_key(event->scancode), shift));
    }
    return command;
}

void
sc_app_helper_handle_event(SDL_Window *window, const SDL_Event *event) {
    SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    // For Scrcpy.app to hide its status window as soon as the mirror shows
    static bool shown = false;
    if (event->type == SDL_EVENT_WINDOW_SHOWN && !shown) {
        shown = true;
        sc_app_helper_print("shown");
    }
    // For the Window menu's Minimize. Not every event comes here (not
    // SDL_EVENT_WINDOW_RESTORED): check the flag on any event
    static bool minimized = false;
    if (!!(flags & SDL_WINDOW_MINIMIZED) != minimized) {
        minimized = !minimized;
        sc_app_helper_print(minimized ? "minimized on" : "minimized off");
    }
    if (event->type != SDL_EVENT_WINDOW_MOVED
            && event->type != SDL_EVENT_WINDOW_RESIZED) {
        return;
    }
    // For the View menu's Enter or Exit Full Screen
    static bool fullscreen = false;
    bool now = flags & SDL_WINDOW_FULLSCREEN;
    if (now != fullscreen) {
        fullscreen = now;
        sc_app_helper_print(now ? "fullscreen on" : "fullscreen off");
    }
    print_frame(window);
}

void
sc_app_helper_print_scid(uint32_t scid) {
    printf("[scrcpy-app] scid %08" PRIx32 "\n", scid);
    fflush(stdout);
}

void
sc_app_helper_print(const char *request) {
    printf("[scrcpy-app] %s\n", request);
    fflush(stdout);
}
