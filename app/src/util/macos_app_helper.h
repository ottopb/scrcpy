#ifndef SC_MACOS_APP_HELPER_H
#define SC_MACOS_APP_HELPER_H

#include <stdbool.h>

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
