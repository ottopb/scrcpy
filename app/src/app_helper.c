#include "app_helper.h"

#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <SDL3/SDL.h>

#include "events.h"
#include "input_manager.h"
#include "screen.h"
#include "util/log.h"
#include "util/macos_app_helper.h"
#include "util/sdl.h"
#include "util/thread.h"
#include "util/tick.h"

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
    // With SCRCPY_APP_DEFER_SHOW=1: show the window, and with "key", make it
    // key and ask for the activation (the active app must hand it over, see
    // "yield-to" in read_commands())
    {"show", SC_APP_COMMAND_SHOW},
    {"show key", SC_APP_COMMAND_SHOW_KEY},
    // The link stalled (no packet, and adb does not answer): hold the picture
    // as if the stream had ended
    {"hold", SC_APP_COMMAND_HOLD},
};

static struct sc_input_manager *app_im;

// Each step of Larger and Smaller scales the window by this factor
#define SCALE_STEP 1.15f
// Smaller stops at this width (in points)
#define MIN_WIDTH 160

// Zoom's frame, and the one before it, to zoom back to
static SDL_Rect zoomed;
static SDL_Rect unzoomed;

// SCRCPY_APP_DEFER_SHOW=1, until "show" (read by the audio thread too)
static atomic_bool defer_show;
// The first frame was uploaded to the texture
static bool has_frame;

// Once the stream ends, the picture stays for HOLD_GRACE_MS, then dims to
// HOLD_BRIGHTNESS (of 255) over HOLD_FADE_MS
#define HOLD_GRACE_MS 2500
#define HOLD_FADE_MS 300
#define HOLD_BRIGHTNESS 140
// The last picture is kept in the file SCRCPY_APP_SNAPSHOT names (if any),
// downscaled to this long edge (in pixels). Reading it back stalls the GPU, so
// it is written once the picture has not changed for a second, and while it
// keeps changing at most every SNAPSHOT_EVERY_MS
#define SNAPSHOT_MAX 1024
#define SNAPSHOT_EVERY_MS 5000
static int snapshot_fd = -1;
// Since when frames came that the snapshot does not have (0: none), and
// whether one was written
static uint64_t snapshot_stale_since;
static bool snapshot_written;

// The stats line's delay counts from the minimum of the last 30 s
#define STATS_WINDOW_S 30

// The counters of the stats line, from the main, decoder and demuxer threads
static struct {
    pthread_mutex_t mutex;
    SDL_TimerID timer;
    uint32_t rendered;
    uint32_t skipped;
    uint64_t bytes;
    // The offsets (arrival - pts) of the second's packets, and the minimum
    // offset of each of the last seconds with packets: the delay is the
    // second's mean offset above the window's minimum, which follows the
    // drift between the computer's and the device's clocks
    sc_tick offset_sum;
    uint32_t offset_count;
    sc_tick second_min;
    sc_tick mins[STATS_WINDOW_S];
    unsigned min_count;
    unsigned min_index;
    sc_tick last_delay;
} stats = {
    .mutex = PTHREAD_MUTEX_INITIALIZER,
};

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

bool
sc_app_helper_reorient(struct sc_size content, uint16_t *width,
                       uint16_t *height) {
    if (!*width || !*height
            || (*width > *height) == (content.width > content.height)) {
        return false;
    }
    uint16_t w = *width;
    *width = *height;
    *height = w;
    return true;
}

void
sc_app_helper_fit_window(struct sc_screen *screen) {
    SDL_Rect frame;
    if (get_frame(screen->window, &frame)) {
        set_window_width(screen, frame.w, true);
    }
}

// Redraw the window (sc_screen_render() is private)
static void
render(struct sc_screen *screen) {
    SDL_Event event = {
        .window = {
            .type = SDL_EVENT_WINDOW_EXPOSED,
            .windowID = SDL_GetWindowID(screen->window),
        },
    };
    sc_screen_handle_event(screen, &event);
}

// Show the deferred window, in front, exactly at its frame (set at its
// creation, and when the stream opened)
static void
show(struct sc_screen *screen, bool key) {
    if (!defer_show) {
        return;
    }
    defer_show = false;
    if (!screen->window_shown) {
        // The stream is not open yet: it shows the window as usual
        return;
    }
    if (key) {
        sc_macos_app_helper_activate();
    }
    // Without activation, SDL only orders the window in
    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, key ? "1" : "0");
    sc_sdl_show_window(screen->window);
    SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
    void *nswindow = get_nswindow(screen->window);
    if (nswindow) {
        // In front of the windows of other apps (the previous mirror's)
        sc_macos_app_helper_order_front(nswindow);
    }
    render(screen);
}

void
sc_app_helper_run(struct sc_input_manager *im, enum sc_app_command command) {
    struct sc_screen *screen = im->screen;
    SDL_Window *window = screen->window;
    switch (command) {
        case SC_APP_COMMAND_IGNORE:
            return;
        case SC_APP_COMMAND_QUIT:
            // A swap quits the old mirror whatever the mouse does: the
            // release must reach the device before the controller stops
            if (sc_input_manager_release_buttons(im)) {
                SDL_Delay(50);
            }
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
            // While deferred, the window enters full screen as it shows
            if (screen->video) {
                sc_screen_toggle_fullscreen(screen);
            }
            return;
        case SC_APP_COMMAND_SHOW:
        case SC_APP_COMMAND_SHOW_KEY:
            show(screen, command == SC_APP_COMMAND_SHOW_KEY);
            return;
        case SC_APP_COMMAND_HOLD:
            if (has_frame && !screen->disconnected) {
                // The server may still run: release a press while it can
                sc_input_manager_release_buttons(im);
                sc_push_event(SC_EVENT_DEVICE_DISCONNECTED);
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

// Hand the activation to another process (a new scrcpy, by its pid): since
// macOS 14, an app activates only if the active app yields to it
static void
run_yield_to(void *userdata) {
    pid_t pid = (pid_t) (intptr_t) userdata;
    sc_macos_app_helper_yield_to(pid);
    sc_app_helper_print("yielded");
}

// Move the window to a frame (as "[scrcpy-app] window" prints it), before
// "show": Scrcpy.app swaps it in where the previous mirror's window is now
static void
run_frame(void *userdata) {
    SDL_Rect *frame = userdata;
    set_frame(app_im->screen->window, frame);
    free(frame);
}

// Name the window: a held one says why it still waits
static void
run_title(void *userdata) {
    char *title = userdata;
    SDL_SetWindowTitle(app_im->screen->window, title);
    free(title);
}

static int
read_commands(void *userdata) {
    (void) userdata;
    char line[256];
    while (fgets(line, sizeof(line), stdin)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *end;
        if (!strncmp(line, "yield-to ", 9)) {
            long pid = strtol(line + 9, &end, 10);
            if (pid > 0 && !*end) {
                sc_run_on_main_thread(run_yield_to, (void *) (intptr_t) pid,
                                      false);
                continue;
            }
        }
        if (!strncmp(line, "title ", 6)) {
            char *title = strdup(line + 6);
            if (title) {
                sc_run_on_main_thread(run_title, title, false);
            }
            continue;
        }
        SDL_Rect f;
        char c;
        if (sscanf(line, "frame %d %d %d %d%c", &f.x, &f.y, &f.w, &f.h, &c) == 4
                && f.w > 0 && f.h > 0) {
            SDL_Rect *frame = malloc(sizeof(*frame));
            if (frame) {
                *frame = f;
                sc_run_on_main_thread(run_frame, frame, false);
            }
            continue;
        }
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
    const char *defer = getenv("SCRCPY_APP_DEFER_SHOW");
    defer_show = defer && !strcmp(defer, "1");
    const char *snapshot = getenv("SCRCPY_APP_SNAPSHOT");
    if (snapshot && *snapshot) {
        snapshot_fd = open(snapshot, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    }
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
        // Where it opened (sc_app_helper_reorient() may have changed it)
        print_frame(window);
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

static void
on_parent_exit(void) {
    LOGI("Scrcpy.app exited");
    sc_push_event(SDL_EVENT_QUIT);
}

void
sc_app_helper_watch_parent(void) {
    sc_macos_app_helper_watch_parent(on_parent_exit);
}

bool
sc_app_helper_defers_show(void) {
    return defer_show;
}

// Keep the picture for Scrcpy.app (SCRCPY_APP_SNAPSHOT), which shows it if
// scrcpy crashes: three native uint32_t (width, height and bytes per row),
// then the rows of pixels in BGRA (SDL_PIXELFORMAT_ARGB8888), rewritten in
// place (it mostly stays in the page cache)
static void
write_snapshot(void *userdata) {
    (void) userdata;
    struct sc_screen *screen = app_im->screen;
    SDL_Renderer *renderer = screen->renderer;
    SDL_Texture *texture = sc_texture_get(&screen->tex);
    struct sc_size size = sc_texture_get_frame_size(&screen->tex);
    if (!texture || !size.width || !size.height || defer_show
            || screen->im.disconnected) {
        return;
    }
    uint32_t edge = MAX(size.width, size.height);
    int w = (uint32_t) size.width * MIN(edge, SNAPSHOT_MAX) / edge;
    int h = (uint32_t) size.height * MIN(edge, SNAPSHOT_MAX) / edge;
    static SDL_Texture *target;
    if (!target || target->w != w || target->h != h) {
        SDL_DestroyTexture(target);
        target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                   SDL_TEXTUREACCESS_TARGET, w, h);
        if (!target) {
            return;
        }
    }
    SDL_FRect src = {0, 0, size.width, size.height};
    SDL_SetRenderTarget(renderer, target);
    SDL_RenderTexture(renderer, texture, &src, NULL);
    SDL_Surface *surface = SDL_RenderReadPixels(renderer, NULL);
    SDL_SetRenderTarget(renderer, NULL);
    if (surface && surface->format != SDL_PIXELFORMAT_ARGB8888) {
        SDL_Surface *converted =
            SDL_ConvertSurface(surface, SDL_PIXELFORMAT_ARGB8888);
        SDL_DestroySurface(surface);
        surface = converted;
    }
    if (!surface) {
        return;
    }
    uint32_t header[3] = {surface->w, surface->h, surface->pitch};
    pwrite(snapshot_fd, header, sizeof(header), 0);
    pwrite(snapshot_fd, surface->pixels, (size_t) surface->pitch * surface->h,
           sizeof(header));
    SDL_DestroySurface(surface);
}

static uint32_t
print_stats(void *userdata, SDL_TimerID timer, uint32_t interval) {
    (void) userdata;
    (void) timer;
    pthread_mutex_lock(&stats.mutex);
    if (stats.offset_count) {
        stats.mins[stats.min_index] = stats.second_min;
        stats.min_index = (stats.min_index + 1) % STATS_WINDOW_S;
        if (stats.min_count < STATS_WINDOW_S) {
            ++stats.min_count;
        }
        sc_tick min = stats.second_min;
        for (unsigned i = 0; i < stats.min_count; ++i) {
            if (stats.mins[i] < min) {
                min = stats.mins[i];
            }
        }
        stats.last_delay = stats.offset_sum / stats.offset_count - min;
    }
    printf("[scrcpy-app] stats fps=%" PRIu32 " kbps=%" PRIu64 " skipped=%"
           PRIu32 " delay_ms=%" PRId64 "\n", stats.rendered,
           stats.bytes * 8 / 1000, stats.skipped,
           (int64_t) SC_TICK_TO_MS(stats.last_delay));
    fflush(stdout);
    if (snapshot_fd != -1) {
        uint64_t now = SDL_GetTicks();
        if (stats.rendered && !snapshot_stale_since) {
            snapshot_stale_since = now;
        }
        // The first picture at once, then once it settled or went on
        // changing for SNAPSHOT_EVERY_MS
        if (snapshot_stale_since && (!snapshot_written || !stats.rendered
                || now - snapshot_stale_since >= SNAPSHOT_EVERY_MS)) {
            snapshot_stale_since = 0;
            snapshot_written = true;
            sc_run_on_main_thread(write_snapshot, NULL, false);
        }
    }
    stats.rendered = 0;
    stats.skipped = 0;
    stats.bytes = 0;
    stats.offset_sum = 0;
    stats.offset_count = 0;
    pthread_mutex_unlock(&stats.mutex);
    return interval;
}

void
sc_app_helper_on_frame(struct sc_screen *screen) {
    pthread_mutex_lock(&stats.mutex);
    ++stats.rendered;
    pthread_mutex_unlock(&stats.mutex);
    if (has_frame) {
        return;
    }
    has_frame = true;
    printf("[scrcpy-app] frame %" PRIu16 "x%" PRIu16 "\n",
           screen->frame_size.width, screen->frame_size.height);
    fflush(stdout);
    // Count from the first frame
    pthread_mutex_lock(&stats.mutex);
    stats.rendered = 1;
    stats.skipped = 0;
    stats.bytes = 0;
    stats.timer = SDL_AddTimer(1000, print_stats, NULL);
    pthread_mutex_unlock(&stats.mutex);
}

void
sc_app_helper_on_frame_skipped(void) {
    pthread_mutex_lock(&stats.mutex);
    ++stats.skipped;
    pthread_mutex_unlock(&stats.mutex);
}

void
sc_app_helper_on_video_packet(size_t size, int64_t pts) {
    sc_tick now = sc_tick_now();
    pthread_mutex_lock(&stats.mutex);
    // With its header
    stats.bytes += size + 12;
    if (pts >= 0) {
        sc_tick offset = now - pts;
        if (!stats.offset_count || offset < stats.second_min) {
            stats.second_min = offset;
        }
        stats.offset_sum += offset;
        ++stats.offset_count;
    }
    pthread_mutex_unlock(&stats.mutex);
}

static void
set_brightness(struct sc_screen *screen, uint8_t value) {
    SDL_Texture *texture = sc_texture_get(&screen->tex);
    if (texture) {
        SDL_SetTextureColorMod(texture, value, value, value);
        render(screen);
    }
}

void
sc_app_helper_hold(struct sc_screen *screen) {
    if (!has_frame || defer_show || !screen->window_shown) {
        return;
    }

    pthread_mutex_lock(&stats.mutex);
    if (stats.timer) {
        SDL_RemoveTimer(stats.timer);
        stats.timer = 0;
    }
    pthread_mutex_unlock(&stats.mutex);

    // Send nothing to the device anymore (also after a demuxer error)
    screen->im.disconnected = true;
    sc_app_helper_print("disconnected");

    uint64_t start = SDL_GetTicks();
    bool faded = false;
    for (;;) {
        int32_t timeout = -1;
        if (!faded) {
            uint64_t elapsed = SDL_GetTicks() - start;
            if (elapsed < HOLD_GRACE_MS) {
                timeout = HOLD_GRACE_MS - elapsed;
            } else {
                uint64_t t = MIN(elapsed - HOLD_GRACE_MS, HOLD_FADE_MS);
                set_brightness(screen, 255 - (255 - HOLD_BRIGHTNESS) * t
                                           / HOLD_FADE_MS);
                faded = t == HOLD_FADE_MS;
                timeout = faded ? -1 : 16;
            }
        }

        SDL_Event event;
        if (!SDL_WaitEventTimeout(&event, timeout)) {
            if (timeout < 0) {
                LOGE("SDL_WaitEvent() error: %s", SDL_GetError());
                return;
            }
            continue;
        }
        switch (event.type) {
            case SDL_EVENT_QUIT:
                LOGD("User requested to quit");
                // Not a crash: Scrcpy.app quits too
                sc_app_helper_print("closed");
                return;
            case SC_EVENT_OPEN_WINDOW:
                free(event.user.data1);
                break;
            default:
                // The window's events, not the stream's
                if (event.type < SDL_EVENT_USER) {
                    sc_screen_handle_event(screen, &event);
                }
        }
    }
}
