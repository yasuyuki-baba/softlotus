#import <CoreAudioKit/AUViewController.h>
#import "IPlugAUAudioUnit.h"
#include "../SoftLotus.h"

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
    NSScrollView* viewport = [[NSScrollView alloc] initWithFrame:NSMakeRect (0, 0, PLUG_WIDTH, PLUG_HEIGHT)];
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
    NSScrollView* viewport = (NSScrollView*)self.view;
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
