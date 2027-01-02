#import <CoreAudioKit/AUViewController.h>
#import "IPlugAUAudioUnit.h"
#include "../SoftLotus.h"
#include "../PresetPaths.h"
#include "UserFolderBookmark.h"
#include <pwd.h>

namespace
{
NSString* const desktopFolder = @"Library/Application Support/Soft Lotus/Presets/User";

void suggestDesktopFolder (NSOpenPanel* panel)
{
    // NSHomeDirectory points inside the extension sandbox. Give the system
    // picker a starting location without attempting to open it ourselves.
    passwd account {}, *result = nullptr;
    char buffer[16384];
    if (getpwuid_r (getuid(), &account, buffer, sizeof (buffer), &result) || !result || !result->pw_dir) return;
    NSURL* home = [NSURL fileURLWithFileSystemRepresentation:result->pw_dir isDirectory:YES relativeToURL:nil];
    panel.directoryURL = [home URLByAppendingPathComponent:desktopFolder isDirectory:YES];
}
}

@interface SoftLotusViewport : NSScrollView
@property(nonatomic, weak) NSWindow* presetSheet;
- (void)offerSharing;
- (void)chooseFolder;
@end

// A host may close the editor while a sheet or its completion is pending.
// Only deliver the result to the same, still attached canvas.
static SoftLotusViewport* viewportForCanvas (NSView* canvas)
{
    NSScrollView* viewport = canvas.enclosingScrollView;
    if (!canvas.window || viewport.documentView != canvas || ![viewport isKindOfClass:SoftLotusViewport.class])
        return nil;
    return (SoftLotusViewport*)viewport;
}

@implementation SoftLotusViewport
- (void)offerSharing
{
    __weak NSView* canvas = self.documentView;
    NSWindow* window = canvas.window;
    if (!window || window.attachedSheet) return;
    try
    {
        using namespace softlotus::presets;
        if (!UserFolderBookmark (root()).claimSharingOffer()) return;
    }
    catch (const std::exception&)
    {
        // A busy or inaccessible settings directory must not block the editor.
        return;
    }

    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = @"Share User Presets?";
    alert.informativeText = [NSString stringWithFormat:
        @"Use the same user presets in AUv3, VST3, CLAP and the standalone app.\n\n"
         "Recommended folder\n~/%@\n\nYou can change this later in the preset menu.", desktopFolder];
    [alert addButtonWithTitle:@"Choose Folder..."];
    [alert addButtonWithTitle:@"Keep Default"].keyEquivalent = @"\033";
    self.presetSheet = alert.window;
    [alert beginSheetModalForWindow:window completionHandler:^(NSModalResponse response) {
        if (response != NSAlertFirstButtonReturn) return;
        // Wait for the alert to detach before showing the picker.
        dispatch_async (dispatch_get_main_queue(), ^{ [viewportForCanvas (canvas) chooseFolder]; });
    }];
}

- (void)chooseFolder
{
    __weak NSView* canvas = self.documentView;
    NSWindow* window = canvas.window;
    if (!window) return;
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.canChooseFiles = NO;
    panel.canChooseDirectories = YES;
    panel.canCreateDirectories = YES;
    panel.prompt = @"Choose";
    panel.message = [NSString stringWithFormat:
        @"Choose the User folder. Open VST3 or CLAP once to create it.\n~/%@", desktopFolder];
    suggestDesktopFolder (panel);
    self.presetSheet = panel;
    [panel beginSheetModalForWindow:window completionHandler:^(NSModalResponse response) {
        SoftLotusViewport* viewport = viewportForCanvas (canvas);
        if (response != NSModalResponseOK || !viewport) return;
        try
        {
            using namespace softlotus::presets;
            const auto* path = panel.URL.fileSystemRepresentation;
            if (path) chooseUserFolder (root(), path);
        }
        catch (const std::exception& e)
        {
            NSAlert* error = [[NSAlert alloc] init];
            error.messageText = @"Soft Lotus presets";
            error.informativeText = [NSString stringWithUTF8String:softlotus::presets::issueReason (e).c_str()];
            viewport.presetSheet = error.window;
            [error beginSheetModalForWindow:viewport.window completionHandler:nil];
        }
    }];
}
@end

void softlotus::presets::promptForUserFolder (void* editor)
{
    [viewportForCanvas ((__bridge NSView*)editor) chooseFolder];
}

// A host owns its window size. Keep Advanced accessible when the window stays
// at the Basic height, including when a DAW embeds the editor in a small strip.
@interface SoftLotusViewController : AUViewController <AUAudioUnitFactory>
@property(nonatomic, strong) IPLUG_AUAUDIOUNIT* unit;
@end

@implementation SoftLotusViewController
- (AUAudioUnit*)createAudioUnitWithComponentDescription:(AudioComponentDescription)desc error:(NSError**)error
{
    self.unit = [[IPLUG_AUAUDIOUNIT alloc] initWithComponentDescription:desc error:error];
    return self.unit;
}

- (void)loadView
{
    NSScrollView* viewport = [[SoftLotusViewport alloc] initWithFrame:NSMakeRect (0, 0, PLUG_WIDTH, PLUG_HEIGHT)];
    viewport.backgroundColor = [NSColor colorWithRed:28./255 green:32./255 blue:38./255 alpha:1];
    viewport.hasVerticalScroller = YES;
    viewport.hasHorizontalScroller = YES;
    viewport.autohidesScrollers = YES;
    self.view = viewport;
    self.preferredContentSize = viewport.frame.size;
}

- (void)viewWillAppear
{
    [super viewWillAppear];
    NSScrollView* viewport = (NSScrollView*)self.view;
    if (!viewport.documentView) viewport.documentView = [self.unit openWindow:nil];
    [self.unit hostResized:viewport.contentSize];
}

- (void)viewDidAppear
{
    [super viewDidAppear];
    [(SoftLotusViewport*)self.view offerSharing];
}

- (void)viewDidLayout
{
    [super viewDidLayout];
    NSScrollView* viewport = (NSScrollView*)self.view;
    if (viewport.documentView) [self.unit hostResized:viewport.contentSize];
}

- (void)viewDidDisappear
{
    SoftLotusViewport* viewport = (SoftLotusViewport*)self.view;
    NSWindow* sheet = viewport.presetSheet;
    [sheet.sheetParent endSheet:sheet returnCode:NSModalResponseCancel];
    // The canvas calls the delegate back when removed. Enter its close guard first.
    [self.unit closeWindow];
    viewport.documentView = nil;
    [super viewDidDisappear];
}
@end

void SoftLotus::OnParentWindowResize (int width, int height)
{
    if (width <= 0 || height <= 0) return;
    hostWidth = width;
    hostHeight = height;
    if (auto* ui = GetUI())
        ui->Resize (std::clamp (width, PLUG_MIN_WIDTH, PLUG_MAX_WIDTH),
                    std::clamp (height, advancedView ? 860 : PLUG_MIN_HEIGHT, PLUG_MAX_HEIGHT), 1.f, false);
}
