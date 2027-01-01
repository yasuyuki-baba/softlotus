#import <UIKit/UIKit.h>
#import "IPlugAUViewController.h"
#include "../SoftLotus.h"
#include "../ui/IPadEditor.h"
#include "../ui/IPadLayout.h"

// A compact host can be shorter than the knobs, or narrower than the header.
// Keep the same scroll view for the editor's lifetime. Moving an attached
// iPlug2 Metal view to another parent destroys its display link.
@interface SoftLotusViewport : UIScrollView
@property (nonatomic, weak) UIView* editor;
@property (nonatomic, assign) iplug::igraphics::IGraphics* graphics;
@end

@implementation SoftLotusViewport
- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer*)recognizer
{
    if (recognizer == self.panGestureRecognizer && self.graphics && self.editor.superview == self)
    {
        // Let knob and slider drags own the touch from the initial position.
        const CGPoint point = [recognizer locationInView:self.editor];
        const CGPoint delta = [self.panGestureRecognizer translationInView:self.editor];
        const auto scale = self.graphics->GetDrawScale();
        if (self.graphics->RespondsToGesture ((point.x - delta.x) / scale, (point.y - delta.y) / scale))
            return NO;
    }
    return [super gestureRecognizerShouldBegin:recognizer];
}
@end

@interface SoftLotusViewController : IPLUG_AUVIEWCONTROLLER
@end

@implementation SoftLotusViewController
- (void)loadView
{
    SoftLotusViewport* viewport = [SoftLotusViewport new];
    viewport.backgroundColor = [UIColor colorWithRed:28./255 green:32./255 blue:38./255 alpha:1];
    viewport.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
    viewport.indicatorStyle = UIScrollViewIndicatorStyleWhite;
    self.view = viewport;
}

- (void)viewWillAppear:(BOOL)animated
{
    [super viewWillAppear:animated];
    // Some hosts laid out the controller before the graphics view existed.
    [self.view setNeedsLayout];
}

- (void)viewDidDisappear:(BOOL)animated
{
    SoftLotusViewport* viewport = (SoftLotusViewport*)self.view;
    // The SDK's preset popover borrows its menu from the editor. Stop it
    // accepting input before the AU closes the graphics window.
    UIViewController* popup = viewport.window.rootViewController.presentedViewController;
    if (viewport.editor && popup.popoverPresentationController.sourceView == viewport.editor)
        [popup dismissViewControllerAnimated:NO completion:nil];
    viewport.graphics = nullptr;
    viewport.editor = nil;
    [super viewDidDisappear:animated];
}
@end

bool SoftLotus::OnHostRequestingSupportedViewConfiguration (int width, int height)
{
    return (width == 0 && height == 0) || (width >= 320 && height >= 200);
}

void SoftLotus::OnParentWindowResize (int width, int height)
{
    if (GetUI() && width > 0 && height > 0)
        softlotus::ui::ipad::fit (*GetUI(), advancedView);
}

namespace softlotus::ui::ipad
{
void fit (iplug::igraphics::IGraphics& graphics, bool advanced)
{
    UIView* editor = (__bridge UIView*)graphics.GetWindow();
    if (![editor.superview isKindOfClass:SoftLotusViewport.class]) return;
    SoftLotusViewport* viewport = (SoftLotusViewport*)editor.superview;
    const auto bounds = viewport.bounds.size;
    if (bounds.width < 1 || bounds.height < 1) return;
    viewport.editor = editor;
    viewport.graphics = &graphics;
    const auto size = layout (int (bounds.width), int (bounds.height), advanced);
    graphics.Resize (size.width, size.height, size.scale, false);
    const CGSize content = editor.bounds.size;
    const CGFloat x = std::max (0., (bounds.width - content.width) * .5);
    const CGFloat y = std::max (0., (bounds.height - content.height) * .5);
    const auto insets = UIEdgeInsetsMake (y, x, y, x);
    if (CGSizeEqualToSize (viewport.contentSize, content)
        && UIEdgeInsetsEqualToEdgeInsets (viewport.contentInset, insets)) return;
    viewport.contentSize = content;
    viewport.contentInset = insets;
    viewport.contentOffset = CGPointMake (-x, -y);
    [viewport flashScrollIndicators];
}

// A popover can still be dismissing when its action requests text entry.
// Don't retain the host or call a C++ control after its view has detached.
static void present (UIView* view, UIAlertController* dialog)
{
    __weak UIView* editor = view;
    UIViewController* root = view.window.rootViewController;
    void (^show)(void) = ^{
        UIViewController* presenter = editor.window.rootViewController;
        if (editor.superview && !presenter.presentedViewController)
            [presenter presentViewController:dialog animated:YES completion:nil];
    };
    UIViewController* previous = root.presentedViewController;
    if (previous.isBeingDismissed && [previous.transitionCoordinator animateAlongsideTransition:nil
        completion:^(id<UIViewControllerTransitionCoordinatorContext>) { show(); }]) return;
    dispatch_async (dispatch_get_main_queue(), show);
}

void reveal (iplug::igraphics::IGraphics& graphics, const iplug::igraphics::IRECT& panel)
{
    UIView* editor = (__bridge UIView*)graphics.GetWindow();
    if (![editor.superview isKindOfClass:SoftLotusViewport.class]) return;
    auto* viewport = (SoftLotusViewport*)editor.superview;
    const CGFloat scale = graphics.GetDrawScale();
    const CGSize available = viewport.bounds.size;
    const auto rect = CGRectMake (scale * panel.L, scale * panel.T,
        std::min (available.width, scale * panel.W()), std::min (available.height, scale * panel.H()));
    [viewport scrollRectToVisible:rect animated:YES];
}

void copyAddress (const char* url)
{
    UIPasteboard.generalPasteboard.string = @(url);
}

void prompt (iplug::igraphics::IGraphics& graphics, const char* title, const char* value, bool numeric,
             std::function<void (const char*)> commit)
{
    __weak UIView* editor = (__bridge UIView*)graphics.GetWindow();
    auto* alert = [UIAlertController alertControllerWithTitle:@(title) message:nil
                                              preferredStyle:UIAlertControllerStyleAlert];
    NSString* initial = @(value);
    [alert addTextFieldWithConfigurationHandler:^(UITextField* field) {
        field.text = initial;
        field.keyboardType = numeric ? UIKeyboardTypeNumbersAndPunctuation : UIKeyboardTypeDefault;
        field.autocorrectionType = UITextAutocorrectionTypeNo;
        field.autocapitalizationType = UITextAutocapitalizationTypeNone;
        field.clearButtonMode = UITextFieldViewModeWhileEditing;
    }];
    UITextField* field = alert.textFields.firstObject;
    [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        if (editor.window && field.text.length) commit (field.text.UTF8String);
    }]];
    alert.preferredAction = alert.actions.lastObject;
    present (editor, alert);
}

void message (iplug::igraphics::IGraphics& graphics, const char* title, const char* body,
              std::function<void()> confirmDelete)
{
    __weak UIView* editor = (__bridge UIView*)graphics.GetWindow();
    auto* alert = [UIAlertController alertControllerWithTitle:@(title) message:@(body)
                                              preferredStyle:UIAlertControllerStyleAlert];
    if (confirmDelete)
        [alert addAction:[UIAlertAction actionWithTitle:@"Delete" style:UIAlertActionStyleDestructive
            handler:^(UIAlertAction*) { if (editor.window) confirmDelete(); }]];
    [alert addAction:[UIAlertAction actionWithTitle:confirmDelete ? @"Cancel" : @"OK"
                                             style:UIAlertActionStyleCancel handler:nil]];
    present (editor, alert);
}
}
