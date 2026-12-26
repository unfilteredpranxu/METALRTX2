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

    UILabel* statusLbl = metalrtx::theme::text(metalrtx::java_pack_status(), metalrtx::theme::Type::Caption);
    statusLbl.numberOfLines = 0;
    [_stack addArrangedSubview:statusLbl];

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
            metalrtx::java_packs_install();
            [strongSelf showPacks];
        }];
        [_stack addArrangedSubview:btn];
    }

    // Live pack options section (populated when a loaded pack exposes shaders.properties)
    NSArray<NSString*>* optLines = metalrtx::java_pack_option_lines();
    if (optLines.count > 0) {
        [_stack addArrangedSubview:metalrtx::theme::text(@"Pack Options", metalrtx::theme::Type::Title)];
        NSUInteger limit = MIN(optLines.count, (NSUInteger)32);
        for (NSUInteger i = 0; i < limit; ++i) {
            NSArray<NSString*>* parts = [optLines[i] componentsSeparatedByString:@"|"];
            if (parts.count < 6) continue;
            NSString* optId = parts[0];
            NSString* label = parts[1];
            NSString* kind = parts[2];
            if ([kind isEqualToString:@"toggle"]) {
                UIStackView* optRow = [[UIStackView alloc] init];
                optRow.axis = UILayoutConstraintAxisHorizontal;
                optRow.alignment = UIStackViewAlignmentCenter;
                [optRow addArrangedSubview:metalrtx::theme::text(label, metalrtx::theme::Type::Caption)];
                MetalRTXSwitch* sw = [[MetalRTXSwitch alloc] initWithFrame:CGRectZero];
                sw.on = ([parts[3] integerValue] != 0);
                [sw setChangeHandler:^(BOOL on) {
                    metalrtx::java_pack_set_option(optId, on ? 1.0f : 0.0f);
                }];
                [optRow addArrangedSubview:sw];
                [_stack addArrangedSubview:optRow];
            } else if ([kind isEqualToString:@"steps"] || [kind isEqualToString:@"choice"]) {
                NSArray<NSString*>* choices = [parts[5] componentsSeparatedByString:@","];
                if (choices.count > 1) {
                    NSInteger curIdx = [parts[3] integerValue];
                    if (curIdx < 0 || curIdx >= (NSInteger)choices.count) curIdx = 0;
                    UIStackView* optRow = [[UIStackView alloc] init];
                    optRow.axis = UILayoutConstraintAxisHorizontal;
                    optRow.alignment = UIStackViewAlignmentCenter;
                    optRow.spacing = 8.0;
                    [optRow addArrangedSubview:metalrtx::theme::text(label, metalrtx::theme::Type::Caption)];
                    MetalRTXPressable* chip = [[MetalRTXPressable alloc] initWithFrame:CGRectZero];
                    chip.backgroundColor = metalrtx::theme::surface_highest();
                    chip.layer.cornerRadius = 10.0;
                    UILabel* valLbl = metalrtx::theme::text(choices[curIdx], metalrtx::theme::Type::Caption);
                    valLbl.translatesAutoresizingMaskIntoConstraints = NO;
                    valLbl.userInteractionEnabled = NO;
                    [chip addSubview:valLbl];
                    [NSLayoutConstraint activateConstraints:@[
                        [valLbl.topAnchor constraintEqualToAnchor:chip.topAnchor constant:6.0],
                        [valLbl.bottomAnchor constraintEqualToAnchor:chip.bottomAnchor constant:-6.0],
                        [valLbl.leadingAnchor constraintEqualToAnchor:chip.leadingAnchor constant:10.0],
                        [valLbl.trailingAnchor constraintEqualToAnchor:chip.trailingAnchor constant:-10.0],
                    ]];
                    __block NSInteger blockIdx = curIdx;
                    [chip setTapHandler:^{
                        blockIdx = (blockIdx + 1) % (NSInteger)choices.count;
                        valLbl.text = choices[blockIdx];
                        metalrtx::java_pack_set_option(optId, static_cast<float>(blockIdx));
                    }];
                    [optRow addArrangedSubview:chip];
                    [_stack addArrangedSubview:optRow];
                }
            }
        }
        MetalRTXPressable* applyBtn = [[MetalRTXPressable alloc] initWithFrame:CGRectZero];
        applyBtn.backgroundColor = metalrtx::theme::primary_container();
        applyBtn.layer.cornerRadius = 12.0;
        UILabel* applyLbl = metalrtx::theme::text(@"Apply Pack Options", metalrtx::theme::Type::Body);
        applyLbl.textColor = metalrtx::theme::on_primary_container();
        applyLbl.textAlignment = NSTextAlignmentCenter;
        applyLbl.translatesAutoresizingMaskIntoConstraints = NO;
        applyLbl.userInteractionEnabled = NO;
        [applyBtn addSubview:applyLbl];
        [NSLayoutConstraint activateConstraints:@[
            [applyLbl.topAnchor constraintEqualToAnchor:applyBtn.topAnchor constant:10.0],
            [applyLbl.bottomAnchor constraintEqualToAnchor:applyBtn.bottomAnchor constant:-10.0],
            [applyLbl.leadingAnchor constraintEqualToAnchor:applyBtn.leadingAnchor constant:12.0],
            [applyLbl.trailingAnchor constraintEqualToAnchor:applyBtn.trailingAnchor constant:-12.0],
        ]];
        __weak typeof(self) weakApply = self;
        [applyBtn setTapHandler:^{
            __strong typeof(weakApply) strongApply = weakApply;
            if (!strongApply) return;
            metalrtx::java_pack_set_option(@"java.apply", 1.0f);
            [strongApply showPacks];
        }];
        [_stack addArrangedSubview:applyBtn];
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

    auto add_float_slider = [&](NSString* title, NSString* key, float defVal, float minVal, float maxVal, NSInteger steps) {
        float cur = ([defaults objectForKey:key] != nil) ? [defaults floatForKey:key] : defVal;
        float t = (maxVal > minVal) ? (cur - minVal) / (maxVal - minVal) : 0.0f;
        NSInteger initStep = static_cast<NSInteger>(lroundf(t * static_cast<float>(steps)));
        UILabel* lbl = metalrtx::theme::text([NSString stringWithFormat:@"%@: %.2f", title, cur], metalrtx::theme::Type::Caption);
        MetalRTXSlider* sl = [[MetalRTXSlider alloc] initWithSteps:steps step:initStep];
        [sl setChangeHandler:^(NSInteger step) {
            float val = minVal + (maxVal - minVal) * (static_cast<float>(step) / static_cast<float>(steps));
            [[NSUserDefaults standardUserDefaults] setFloat:val forKey:key];
            lbl.text = [NSString stringWithFormat:@"%@: %.2f", title, val];
        }];
        [_stack addArrangedSubview:lbl];
        [_stack addArrangedSubview:sl];
    };

    add_float_slider(@"Shadow Distance", @"metalrtx_shadow_distance", 96.0f, 32.0f, 256.0f, 14);
    add_float_slider(@"Exposure", @"metalrtx_exposure", 1.0f, 0.25f, 3.0f, 22);
    add_float_slider(@"Bloom", @"metalrtx_bloom_strength", 0.35f, 0.0f, 1.5f, 15);
    add_float_slider(@"Saturation", @"metalrtx_saturation", 1.12f, 0.5f, 2.0f, 15);
    add_float_slider(@"Contrast", @"metalrtx_contrast", 1.06f, 0.7f, 1.6f, 18);
    add_float_slider(@"Vignette", @"metalrtx_vignette", 0.18f, 0.0f, 0.8f, 16);

    UIStackView* aeRow = [[UIStackView alloc] init];
    aeRow.axis = UILayoutConstraintAxisHorizontal;
    aeRow.alignment = UIStackViewAlignmentCenter;
    [aeRow addArrangedSubview:metalrtx::theme::text(@"Auto Exposure", metalrtx::theme::Type::Body)];
    MetalRTXSwitch* aeSw = [[MetalRTXSwitch alloc] initWithFrame:CGRectZero];
    aeSw.on = ([defaults objectForKey:@"metalrtx_auto_exposure"] != nil)
        ? [defaults boolForKey:@"metalrtx_auto_exposure"] : YES;
    [aeSw setChangeHandler:^(BOOL on) {
        [[NSUserDefaults standardUserDefaults] setBool:(on == YES) forKey:@"metalrtx_auto_exposure"];
    }];
    [aeRow addArrangedSubview:aeSw];
    [_stack addArrangedSubview:aeRow];

    NSArray<NSString*>* tonemapNames = @[ @"Reinhard", @"ACES", @"AgX", @"PBR Neutral" ];
    __block NSInteger tmIdx = ([defaults objectForKey:@"metalrtx_tonemap"] != nil)
        ? [defaults integerForKey:@"metalrtx_tonemap"] : 1;
    if (tmIdx < 0 || tmIdx >= (NSInteger)tonemapNames.count) tmIdx = 1;
    UIStackView* tmRow = [[UIStackView alloc] init];
    tmRow.axis = UILayoutConstraintAxisHorizontal;
    tmRow.alignment = UIStackViewAlignmentCenter;
    [tmRow addArrangedSubview:metalrtx::theme::text(@"Tonemapper", metalrtx::theme::Type::Body)];
    MetalRTXPressable* tmChip = [[MetalRTXPressable alloc] initWithFrame:CGRectZero];
    tmChip.backgroundColor = metalrtx::theme::surface_highest();
    tmChip.layer.cornerRadius = 10.0;
    UILabel* tmLbl = metalrtx::theme::text(tonemapNames[tmIdx], metalrtx::theme::Type::Caption);
    tmLbl.translatesAutoresizingMaskIntoConstraints = NO;
    tmLbl.userInteractionEnabled = NO;
    [tmChip addSubview:tmLbl];
    [NSLayoutConstraint activateConstraints:@[
        [tmLbl.topAnchor constraintEqualToAnchor:tmChip.topAnchor constant:6.0],
        [tmLbl.bottomAnchor constraintEqualToAnchor:tmChip.bottomAnchor constant:-6.0],
        [tmLbl.leadingAnchor constraintEqualToAnchor:tmChip.leadingAnchor constant:10.0],
        [tmLbl.trailingAnchor constraintEqualToAnchor:tmChip.trailingAnchor constant:-10.0],
    ]];
    [tmChip setTapHandler:^{
        tmIdx = (tmIdx + 1) % (NSInteger)tonemapNames.count;
        tmLbl.text = tonemapNames[tmIdx];
        [[NSUserDefaults standardUserDefaults] setInteger:tmIdx forKey:@"metalrtx_tonemap"];
    }];
    [tmRow addArrangedSubview:tmChip];
    [_stack addArrangedSubview:tmRow];

    UILabel* logNote = metalrtx::theme::text(
        @"Logs: Documents/MetalRTX/logs/metalrtx_latest.log",
        metalrtx::theme::Type::Caption);
    logNote.numberOfLines = 0;
    [_stack addArrangedSubview:logNote];
}

- (void)resetGroup {}

- (void)resetAll {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    [defaults removeObjectForKey:@"metalrtx_renderer_enabled"];
    [defaults removeObjectForKey:@"metalrtx_shadow_distance"];
    [defaults removeObjectForKey:@"metalrtx_exposure"];
    [defaults removeObjectForKey:@"metalrtx_bloom_strength"];
    [defaults removeObjectForKey:@"metalrtx_saturation"];
    [defaults removeObjectForKey:@"metalrtx_contrast"];
    [defaults removeObjectForKey:@"metalrtx_vignette"];
    [defaults removeObjectForKey:@"metalrtx_auto_exposure"];
    [defaults removeObjectForKey:@"metalrtx_tonemap"];
    [defaults removeObjectForKey:@"metalrtx_ao_strength"];
    [self refresh];
}

@end
