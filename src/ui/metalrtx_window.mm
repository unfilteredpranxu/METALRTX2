#include "metalrtx/ui_overlay.hpp"

/// Passes touches straight through to the game whenever the touch lands on the
/// transparent overlay window itself or its rootViewController's background view.
@implementation MetalRTXWindow

- (UIView*)hitTest:(CGPoint)point withEvent:(UIEvent*)event {
    UIView* hit = [super hitTest:point withEvent:event];
    if (hit == self) {
        return nil;
    }
    if (hit == self.rootViewController.view) {
        return nil;
    }
    return hit;
}

@end
