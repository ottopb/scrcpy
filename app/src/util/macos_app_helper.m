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

void
sc_macos_app_helper_activate(void) {
    if (@available(macOS 14.0, *)) {
        [NSApp activate];
    } else {
        [NSApp activateIgnoringOtherApps:YES];
    }
}

void
sc_macos_app_helper_yield_to(pid_t pid) {
    NSRunningApplication *app =
        [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
    if (!app) {
        return;
    }
    if (@available(macOS 14.0, *)) {
        // As in sc_macos_app_helper_activate_parent(): the target's own
        // activation request is refused, even after a yield
        [NSApp yieldActivationToApplication:app];
        [app activateWithOptions:0];
    } else {
        [app activateWithOptions:NSApplicationActivateIgnoringOtherApps];
    }
}

void
sc_macos_app_helper_order_front(void *nswindow) {
    NSWindow *window = (__bridge NSWindow *) nswindow;
    if (!NSApp.isActive && window.level == NSMainMenuWindowLevel + 1) {
        window.level = NSNormalWindowLevel;
    }
    [window orderFrontRegardless];
}

void
sc_macos_app_helper_watch_parent(void (*on_exit)(void)) {
    pid_t parent = getppid();
    dispatch_queue_t queue =
        dispatch_get_global_queue(QOS_CLASS_UTILITY, 0);
    dispatch_source_t source =
        dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, parent,
                               DISPATCH_PROC_EXIT, queue);
    if (source) {
        dispatch_source_set_event_handler(source, ^{
            dispatch_source_cancel(source);
            on_exit();
        });
        // Never released: it watches for the life of the process
        dispatch_resume(source);
    }
    // It may have exited before the source watched it
    if (!source || getppid() != parent) {
        on_exit();
    }
}
