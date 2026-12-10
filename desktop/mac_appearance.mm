#import <AppKit/AppKit.h>
#include "appearance.h"

void setMacApplicationTheme(WorkspaceTheme theme) {
    NSAppearanceName name = theme == WorkspaceTheme::Dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua;
    NSApp.appearance = [NSAppearance appearanceNamed:name];
}
