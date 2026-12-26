#include "metalrtx/ui_overlay.hpp"
#include "metalrtx/modules.hpp"
#include "metalrtx/theme.hpp"
#import <UIKit/UIKit.h>

namespace metalrtx {
NSArray<NSString*>* list_installed_packs();
} // namespace metalrtx

/// Clean, modifiable Material 3 shader-pack browser & settings view.
@implementation MetalRTXContent {
    UIScrollView* _scroll;
    UIStackView* _stack;
    NSInteger _activeTab;
    NSString* _selectedPack;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        _scroll = [[UIScrollView alloc] init];
        _scroll.translatesAutoresizingMaskIntoConstraints = NO;
        [self addSubview:_scroll];

        _stack = [[UIStackView alloc] init];
        _stack.axis = UILayoutConstraintAxisVertical;
        _stack.spacing = 8.0;
        _stack.translatesAutoresizingMaskIntoConstraints = NO;
        [_scroll addSubview:_stack];

        [NSLayoutConstraint activateConstraints:@[
            [_scroll.topAnchor constraintEqualToAnchor:self.topAnchor],
            [_scroll.bottomAnchor constraintEqualToAnchor:self.bottomAnchor],
            [_scroll.leadingAnchor constraintEqualToAnchor:self.leadingAnchor],
            [_scroll.trailingAnchor constraintEqualToAnchor:self.trailingAnchor],
            [_stack.topAnchor constraintEqualToAnchor:_scroll.topAnchor constant:12.0],
            [_stack.bottomAnchor constraintEqualToAnchor:_scroll.bottomAnchor constant:-12.0],
            [_stack.leadingAnchor constraintEqualToAnchor:_scroll.leadingAnchor constant:12.0],
            [_stack.trailingAnchor constraintEqualToAnchor:_scroll.trailingAnchor constant:-12.0],
            [_stack.widthAnchor constraintEqualToAnchor:_scroll.widthAnchor constant:-24.0],
        ]];
        [self readPacks];
        [self show:0];
    }
    return self;
}

- (void)clearRows {
    for (UIView* v in _stack.arrangedSubviews) {
        [_stack removeArrangedSubview:v];
        [v removeFromSuperview];
    }
}

- (void)show:(NSInteger)tabIndex {
    _activeTab = tabIndex;
    [self refresh];
}

- (void)refresh {
    if (_activeTab == 0) {
        [self showPacks];
    } else {
        [self showSettings];
    }
}

- (void)packTab {
    [self show:0];
}

- (void)readPacks {
    _selectedPack = [[NSUserDefaults standardUserDefaults] stringForKey:@"metalrtx_java_pack"] ?: @"";
}

- (void)readSettings {}

- (void)showPacks {
    [self clearRows];
    UILabel* header = metalrtx::theme::text(@"Shader Packs", metalrtx::theme::Type::Title);
    [_stack addArrangedSubview:header];

    NSArray<NSString*>* packs = metalrtx::list_installed_packs();
    if (packs.count == 0) {
        UILabel* empty = metalrtx::theme::text(
            @"Drop Iris .zip packs into Documents/MetalRTX/packs/",
            metalrtx::theme::Type::Caption);
        empty.numberOfLines = 0;
        [_stack addArrangedSubview:empty];
        return;
    }

    for (NSString* name in packs) {
        UIStackView* row = [[UIStackView alloc] init];
        row.axis = UILayoutConstraintAxisHorizontal;
        row.alignment = UIStackViewAlignmentCenter;
        row.spacing = 12.0;

        MetalRTXRadio* radio = [[MetalRTXRadio alloc] initWithFrame:CGRectZero];
        radio.on = [_selectedPack hasSuffix:name];
        UILabel* label = metalrtx::theme::text(name, metalrtx::theme::Type::Body);
        [row addArrangedSubview:radio];
        [row addArrangedSubview:label];

        MetalRTXPressable* btn = [[MetalRTXPressable alloc] initWithFrame:CGRectZero];
        btn.backgroundColor = metalrtx::theme::surface_highest();
        btn.layer.cornerRadius = 12.0;
        row.translatesAutoresizingMaskIntoConstraints = NO;
        row.userInteractionEnabled = NO;
        [btn addSubview:row];
        [NSLayoutConstraint activateConstraints:@[
            [row.topAnchor constraintEqualToAnchor:btn.topAnchor constant:12.0],
            [row.bottomAnchor constraintEqualToAnchor:btn.bottomAnchor constant:-12.0],
            [row.leadingAnchor constraintEqualToAnchor:btn.leadingAnchor constant:12.0],
            [row.trailingAnchor constraintEqualToAnchor:btn.trailingAnchor constant:-12.0],
        ]];
        __weak typeof(self) weakSelf = self;
        [btn setTapHandler:^{
            __strong typeof(weakSelf) strongSelf = weakSelf;
            if (!strongSelf) return;
            [[NSUserDefaults standardUserDefaults] setObject:name forKey:@"metalrtx_java_pack"];
            strongSelf->_selectedPack = name;
            [strongSelf showPacks];
        }];
        [_stack addArrangedSubview:btn];
    }
}

- (void)showSettings {
    [self clearRows];
    [_stack addArrangedSubview:metalrtx::theme::text(@"Renderer Settings", metalrtx::theme::Type::Title)];

    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    UIStackView* toggleRow = [[UIStackView alloc] init];
    toggleRow.axis = UILayoutConstraintAxisHorizontal;
    toggleRow.alignment = UIStackViewAlignmentCenter;
    [toggleRow addArrangedSubview:metalrtx::theme::text(@"Enable MetalRTX Shaders", metalrtx::theme::Type::Body)];
    MetalRTXSwitch* sw = [[MetalRTXSwitch alloc] initWithFrame:CGRectZero];
    sw.on = [defaults boolForKey:@"metalrtx_renderer_enabled"];
    [sw setChangeHandler:^(BOOL on) {
        metalrtx::set_renderer_enabled(on == YES);
    }];
    [toggleRow addArrangedSubview:sw];
    [_stack addArrangedSubview:toggleRow];

    [_stack addArrangedSubview:metalrtx::theme::text(@"Shadow Distance", metalrtx::theme::Type::Caption)];
    [_stack addArrangedSubview:[[MetalRTXSlider alloc] initWithSteps:16 step:6]];
}

- (void)resetGroup {}

- (void)resetAll {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    [defaults removeObjectForKey:@"metalrtx_renderer_enabled"];
    [defaults removeObjectForKey:@"metalrtx_shadow_distance"];
    [defaults removeObjectForKey:@"metalrtx_exposure"];
    [defaults removeObjectForKey:@"metalrtx_bloom_strength"];
    [defaults removeObjectForKey:@"metalrtx_ao_strength"];
    [self refresh];
}

@end
