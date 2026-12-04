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

#endif
