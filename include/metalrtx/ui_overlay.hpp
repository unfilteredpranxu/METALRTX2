#pragma once
#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

/// Overlay window that passes touches through when hitting the window itself
@interface MetalRTXWindow : UIWindow
@end

/// Floating FPS counter capsule (cornerRadius = 12, padding = {6, 12, 6, 12}).
@interface MetalRTXFpsCapsule : UIView
- (void)showFps:(double)fps;
@end

@interface MetalRTXTabs : UIView
@property (nonatomic, copy) NSArray<NSString*>* names;
@property (nonatomic, assign) NSInteger picked;
- (void)select:(NSInteger)index;
- (void)setSelectionHandler:(void (^)(NSInteger index))handler;
@end

@interface MetalRTXContent : UIView <UIGestureRecognizerDelegate>
- (void)show:(NSInteger)tabIndex;
- (void)refresh;
- (void)packTab;
- (void)readSettings;
- (void)showSettings;
- (void)showPacks;
- (void)readPacks;
- (void)resetGroup;
- (void)resetAll;
@end

@interface MetalRTXMenu : UIViewController <UIDocumentPickerDelegate>
@end

@interface MetalRTXText : UILabel
@end

@interface MetalRTXPressable : UIControl
- (void)setTapHandler:(void (^)(void))handler;
@end

@interface MetalRTXIconButton : MetalRTXPressable
@end

@interface MetalRTXTextButton : MetalRTXPressable
@end

@interface MetalRTXSwitch : UIControl
@property (nonatomic, assign, getter=isOn) BOOL on;
- (void)setChangeHandler:(void (^)(BOOL))handler;
@end

@interface MetalRTXSlider : UIControl
- (instancetype)initWithSteps:(NSInteger)steps step:(NSInteger)step;
- (void)setChangeHandler:(void (^)(NSInteger step))handler;
@end

@interface MetalRTXRadio : UIControl
@property (nonatomic, assign, getter=isOn) BOOL on;
@end

@interface MetalRTXSegments : UIControl
@end

NS_ASSUME_NONNULL_END
