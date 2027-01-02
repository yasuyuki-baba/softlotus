#import <CoreAudioKit/AUViewController.h>
#import "IPlugAUAudioUnit.h"
#include "../SoftLotus.h"
#include "../PresetPaths.h"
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
@property(nonatomic, weak) NSViewController* controller;
@end

@implementation SoftLotusViewport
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

void softlotus::presets::promptForUserFolder (void* editor, FolderChosen onChosen)
{
    __weak NSView* canvas = (__bridge NSView*)editor;
    SoftLotusViewport* owner = viewportForCanvas (canvas);
    NSWindow* window = owner.window;
    if (!window || window.attachedSheet) return;
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.canChooseFiles = NO;
    panel.canChooseDirectories = YES;
    panel.canCreateDirectories = YES;
    panel.title = @"Choose a User Preset Folder";
    panel.prompt = @"Choose Folder";
    panel.message = [NSString stringWithFormat:
        @"Choose a User folder to enable user presets. To share with VST3 and CLAP, select\n~/%@\n"
         "If needed, create it in Finder or open VST3 or CLAP once.", desktopFolder];
    suggestDesktopFolder (panel);
    owner.presetSheet = panel;
    [panel beginSheetModalForWindow:window completionHandler:^(NSModalResponse response) {
        SoftLotusViewport* viewport = viewportForCanvas (canvas);
        if (response != NSModalResponseOK || !viewport) return;
        try
        {
            const auto* path = panel.URL.fileSystemRepresentation;
            if (!path) return;
            const auto directory = chooseUserFolder (root(), path);
            if (!onChosen) return;

            // Return keyboard focus to the original editor after the sheet closes.
            dispatch_async (dispatch_get_main_queue(), ^{
                NSView* view = canvas;
                if (!viewportForCanvas (view)) return;
                [view.window makeFirstResponder:view];
                onChosen (directory);
            });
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
    SoftLotusViewport* viewport = [[SoftLotusViewport alloc] initWithFrame:NSMakeRect (0, 0, PLUG_WIDTH, PLUG_HEIGHT)];
    viewport.controller = self;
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

void SoftLotus::requestMacEditorSize()
{
    // Publish the tab's natural size only on a tab switch. The remote host
    // decides whether to resize, and its layout callbacks set the actual size.
    auto* ui = GetUI();
    if (!ui) return;
    auto* viewport = viewportForCanvas ((__bridge NSView*)ui->GetWindow());
    NSViewController* controller = viewport.controller;
    const int height = advancedView ? advancedEditorHeight : PLUG_HEIGHT;
    if (!controller || controller.preferredContentSize.height == height) return;
    controller.preferredContentSize = NSMakeSize (viewport.bounds.size.width, height);
}

void SoftLotus::OnParentWindowResize (int width, int height)
{
    if (width <= 0 || height <= 0) return;
    hostWidth = width;
    hostHeight = height;
    if (auto* ui = GetUI())
        ui->Resize (std::clamp (width, PLUG_MIN_WIDTH, PLUG_MAX_WIDTH),
                    std::clamp (height, advancedView ? advancedEditorHeight : PLUG_MIN_HEIGHT, PLUG_MAX_HEIGHT), 1.f, false);
}
