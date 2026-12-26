#include "metalrtx/ui_overlay.hpp"
#include "metalrtx/modules.hpp"
#include "metalrtx/theme.hpp"
#import <QuartzCore/CADisplayLink.h>
#import <UIKit/UIKit.h>

@implementation MetalRTXMenu {
    MetalRTXFpsCapsule* _fpsCapsule;
    UIButton* _toggleButton;
    UIView* _panel;
    MetalRTXTabs* _tabs;
    MetalRTXContent* _content;
    CADisplayLink* _displayLink;
    CFTimeInterval _lastTimestamp;
    NSInteger _frameCount;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.clearColor;
    UILayoutGuide* safe = self.view.safeAreaLayoutGuide;

    // 1. Floating FPS capsule (top-left)
    _fpsCapsule = [[MetalRTXFpsCapsule alloc] initWithFrame:CGRectZero];
    _fpsCapsule.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_fpsCapsule];

    // 2. Floating toggle pill button (top-right)
    _toggleButton = [UIButton buttonWithType:UIButtonTypeSystem];
    [_toggleButton setTitle:@"MetalRTX" forState:UIControlStateNormal];
    [_toggleButton setTitleColor:metalrtx::theme::on_primary_container() forState:UIControlStateNormal];
    _toggleButton.titleLabel.font = metalrtx::theme::font(metalrtx::theme::Type::Mono12);
    _toggleButton.backgroundColor = metalrtx::theme::primary_container();
    _toggleButton.layer.cornerRadius = 16.0;
    _toggleButton.contentEdgeInsets = UIEdgeInsetsMake(6.0, 14.0, 6.0, 14.0);
    _toggleButton.translatesAutoresizingMaskIntoConstraints = NO;
    [_toggleButton addTarget:self action:@selector(togglePanel) forControlEvents:UIControlEventTouchUpInside];
    [self.view addSubview:_toggleButton];

    // 3. Collapsible Material 3 panel card holding tabs + pack/settings content
    _panel = [[UIView alloc] init];
    _panel.backgroundColor = [metalrtx::theme::surface() colorWithAlphaComponent:0.95];
    _panel.layer.cornerRadius = 20.0;
    _panel.layer.borderWidth = 1.0;
    _panel.layer.borderColor = metalrtx::theme::outline_variant().CGColor;
    _panel.clipsToBounds = YES;
    _panel.hidden = YES;
    _panel.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_panel];

    _tabs = [[MetalRTXTabs alloc] initWithFrame:CGRectZero];
    _tabs.names = @[ @"Packs", @"Settings" ];
    _tabs.translatesAutoresizingMaskIntoConstraints = NO;
    [_panel addSubview:_tabs];

    _content = [[MetalRTXContent alloc] initWithFrame:CGRectZero];
    _content.translatesAutoresizingMaskIntoConstraints = NO;
    [_panel addSubview:_content];

    __weak typeof(self) weakSelf = self;
    [_tabs setSelectionHandler:^(NSInteger index) {
        __strong typeof(weakSelf) strongSelf = weakSelf;
        if (!strongSelf) return;
        [strongSelf->_content show:index];
    }];

    [NSLayoutConstraint activateConstraints:@[
        [_fpsCapsule.topAnchor constraintEqualToAnchor:safe.topAnchor constant:8.0],
        [_fpsCapsule.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:12.0],

        [_toggleButton.topAnchor constraintEqualToAnchor:safe.topAnchor constant:8.0],
        [_toggleButton.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-12.0],

        [_panel.centerXAnchor constraintEqualToAnchor:safe.centerXAnchor],
        [_panel.centerYAnchor constraintEqualToAnchor:safe.centerYAnchor],
        [_panel.widthAnchor constraintLessThanOrEqualToConstant:420.0],
        [_panel.widthAnchor constraintLessThanOrEqualToAnchor:safe.widthAnchor constant:-32.0],
        [_panel.widthAnchor constraintGreaterThanOrEqualToConstant:280.0],
        [_panel.heightAnchor constraintLessThanOrEqualToAnchor:safe.heightAnchor constant:-100.0],
        [_panel.heightAnchor constraintGreaterThanOrEqualToConstant:300.0],

        [_tabs.topAnchor constraintEqualToAnchor:_panel.topAnchor],
        [_tabs.leadingAnchor constraintEqualToAnchor:_panel.leadingAnchor],
        [_tabs.trailingAnchor constraintEqualToAnchor:_panel.trailingAnchor],

        [_content.topAnchor constraintEqualToAnchor:_tabs.bottomAnchor],
        [_content.leadingAnchor constraintEqualToAnchor:_panel.leadingAnchor],
        [_content.trailingAnchor constraintEqualToAnchor:_panel.trailingAnchor],
        [_content.bottomAnchor constraintEqualToAnchor:_panel.bottomAnchor],
    ]];
}

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    if (!_displayLink) {
        _lastTimestamp = 0.0;
        _frameCount = 0;
        _displayLink = [CADisplayLink displayLinkWithTarget:self selector:@selector(onFrame:)];
        [_displayLink addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
    }
}

- (void)viewWillDisappear:(BOOL)animated {
    [super viewWillDisappear:animated];
    [_displayLink invalidate];
    _displayLink = nil;
}

- (void)onFrame:(CADisplayLink*)link {
    if (_lastTimestamp <= 0.0) {
        _lastTimestamp = link.timestamp;
        _frameCount = 0;
        return;
    }
    ++_frameCount;
    CFTimeInterval elapsed = link.timestamp - _lastTimestamp;
    if (elapsed >= 0.5) {
        double fps = static_cast<double>(_frameCount) / elapsed;
        [_fpsCapsule showFps:fps];
        _lastTimestamp = link.timestamp;
        _frameCount = 0;
    }
}

- (void)togglePanel {
    BOOL willShow = _panel.hidden;
    _panel.hidden = NO;
    _panel.alpha = willShow ? 0.0 : 1.0;
    [UIView animateWithDuration:0.18 animations:^{
        self->_panel.alpha = willShow ? 1.0 : 0.0;
    } completion:^(BOOL /*finished*/) {
        self->_panel.hidden = !willShow;
    }];
    if (willShow) {
        [_content refresh];
    }
}

- (void)documentPicker:(UIDocumentPickerViewController*)controller
    didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    (void)controller;
    (void)urls;
}

@end

namespace metalrtx {

namespace {
MetalRTXWindow* gOverlayWindow = nil;
} // namespace

/// Observes UIApplicationDidBecomeActiveNotification & UISceneDidActivateNotification
/// on the main queue to attach the transparent MetalRTXWindow overlay safely.
void menu_install() {
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    NSArray<NSNotificationName>* names = @[
        UIApplicationDidBecomeActiveNotification,
        UISceneDidActivateNotification,
    ];
    for (NSNotificationName name in names) {
        [center addObserverForName:name
                            object:nil
                             queue:[NSOperationQueue mainQueue]
                        usingBlock:^(NSNotification* /*note*/) {
            if (gOverlayWindow) return;
            for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
                if ([scene isKindOfClass:[UIWindowScene class]] &&
                    scene.activationState == UISceneActivationStateForegroundActive) {
                    UIWindowScene* ws = static_cast<UIWindowScene*>(scene);
                    gOverlayWindow = [[MetalRTXWindow alloc] initWithWindowScene:ws];
                    gOverlayWindow.windowLevel = UIWindowLevelAlert + 1.0;
                    gOverlayWindow.rootViewController = [[MetalRTXMenu alloc] init];
                    gOverlayWindow.hidden = NO;
                    break;
                }
            }
        }];
    }
}

} // namespace metalrtx
