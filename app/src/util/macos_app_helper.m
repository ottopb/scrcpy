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

void
sc_macos_app_helper_setup_window(void *nswindow) {
    ((__bridge NSWindow *) nswindow).animationBehavior =
        NSWindowAnimationBehaviorNone;
}

static CGFloat
main_height(void) {
    return NSScreen.screens.firstObject.frame.size.height;
}

bool
sc_macos_app_helper_get_frame(void *nswindow, int *x, int *y, int *width,
                              int *height) {
    NSWindow *window = (__bridge NSWindow *) nswindow;
    NSRect content = [window contentRectForFrameRect:window.frame];
    *x = (int) content.origin.x;
    *y = (int) (main_height() - NSMaxY(content));
    *width = (int) content.size.width;
    *height = (int) content.size.height;
    return true;
}

int
sc_macos_app_helper_title_bar_height(void *nswindow) {
    NSWindow *window = (__bridge NSWindow *) nswindow;
    NSRect content = [window contentRectForFrameRect:window.frame];
    return (int) (window.frame.size.height - content.size.height);
}

void
sc_macos_app_helper_set_frame(void *nswindow, int x, int y, int width,
                              int height) {
    NSWindow *window = (__bridge NSWindow *) nswindow;
    NSRect content = NSMakeRect(x, main_height() - y - height, width, height);
    [window setFrame:[window frameRectForContentRect:content] display:YES];
}

void
sc_macos_app_helper_activate_parent(void) {
    NSRunningApplication *parent = [NSRunningApplication
        runningApplicationWithProcessIdentifier:getppid()];
    if (@available(macOS 14.0, *)) {
        // The active app may hand its activation to another
        [NSApp yieldActivationToApplication:parent];
        [parent activateWithOptions:0];
    } else {
        [parent activateWithOptions:NSApplicationActivateIgnoringOtherApps];
    }
}
