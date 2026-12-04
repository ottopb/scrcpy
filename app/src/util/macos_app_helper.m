#include "macos_app_helper.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#import <AppKit/AppKit.h>

bool
sc_macos_app_helper_enabled(void) {
    const char *value = getenv("SCRCPY_APP_HELPER");
    return value && !strcmp(value, "1");
}

bool
sc_macos_app_helper_init(void) {
    static bool initialized = false;
    if (initialized) {
        return true;
    }
    initialized = true;

    bool ok = [[NSApplication sharedApplication]
        setActivationPolicy:NSApplicationActivationPolicyAccessory];

    pid_t parent = getppid();
    NSNotificationCenter *center =
        [[NSWorkspace sharedWorkspace] notificationCenter];
    NSOperationQueue *main = [NSOperationQueue mainQueue];

    [center addObserverForName:NSWorkspaceDidHideApplicationNotification
                        object:nil
                         queue:main
                    usingBlock:^(NSNotification *notification) {
        NSRunningApplication *app =
            notification.userInfo[NSWorkspaceApplicationKey];
        if (app.processIdentifier == parent) {
            [NSApp hide:nil];
        }
    }];
    [center addObserverForName:NSWorkspaceDidUnhideApplicationNotification
                        object:nil
                         queue:main
                    usingBlock:^(NSNotification *notification) {
        NSRunningApplication *app =
            notification.userInfo[NSWorkspaceApplicationKey];
        if (app.processIdentifier == parent) {
            [NSApp unhideWithoutActivation];
        }
    }];

    return ok;
}
