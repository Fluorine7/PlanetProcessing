#import <AppKit/AppKit.h>
#include "appearance.h"
#include <QWidget>

bool macTitleBarMatchesTheme(QWidget& widget, WorkspaceTheme theme) {
    NSView* content = reinterpret_cast<NSView*>(widget.winId());
    NSWindow* window = content.window;
    NSView* titleBar = [window standardWindowButton:NSWindowCloseButton].superview;
    NSArray* names = @[NSAppearanceNameAqua, NSAppearanceNameDarkAqua];
    NSString* expected = theme == WorkspaceTheme::Dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua;
    return [[window.effectiveAppearance bestMatchFromAppearancesWithNames:names] isEqualToString:expected]
        && [[titleBar.effectiveAppearance bestMatchFromAppearancesWithNames:names] isEqualToString:expected];
}
