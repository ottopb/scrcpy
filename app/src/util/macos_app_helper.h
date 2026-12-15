#ifndef SC_MACOS_APP_HELPER_H
#define SC_MACOS_APP_HELPER_H

#include <stdbool.h>
#include <sys/types.h>

// Whether scrcpy runs as a helper of Scrcpy.app (SCRCPY_APP_HELPER=1)
bool
sc_macos_app_helper_enabled(void);

// Make scrcpy an accessory app (no Dock icon, no Cmd+Tab entry and no menu
// bar, but its window can still become key), and hide and unhide it whenever
// its parent app (Scrcpy.app) hides or unhides: macOS does not let another
// process hide an accessory app. Return false if scrcpy could not become an
// accessory app.
bool
sc_macos_app_helper_init(void);

// Show and close the window (an NSWindow) at once, without the zoom of a
// document window: Scrcpy.app shows a placeholder in its frame until it shows
void
sc_macos_app_helper_setup_window(void *nswindow);

// Make the parent app (Scrcpy.app) the active app: an accessory app never
// takes the menu bar, so after a click on the window from another app, the
// menu bar would stay that app's. Scrcpy.app then hands the keyboard back.
void
sc_macos_app_helper_activate_parent(void);

// Activate scrcpy (since macOS 14, only if the active app yielded to it)
void
sc_macos_app_helper_activate(void);

// Hand the activation to the process pid, if scrcpy is the active app
void
sc_macos_app_helper_yield_to(pid_t pid);

// Order the window (an NSWindow) in front, even if scrcpy is not active. Full
// screen and not active, it goes back to the normal level: SDL puts it above
// the menu bar as it enters full screen, and again only while it has the
// keyboard
void
sc_macos_app_helper_order_front(void *nswindow);

// Call on_exit (on another thread) once the parent process has exited
void
sc_macos_app_helper_watch_parent(void (*on_exit)(void));

// Get the frame of the window's content (an NSWindow), in SDL's coordinates
// (points, from the top left of the main display)
bool
sc_macos_app_helper_get_frame(void *nswindow, int *x, int *y, int *width,
                              int *height);

// The height of its title bar, 0 if it has none
int
sc_macos_app_helper_title_bar_height(void *nswindow);

// Set it, whether or not AppKit considers the window zoomed
void
sc_macos_app_helper_set_frame(void *nswindow, int x, int y, int width,
                              int height);

#endif
