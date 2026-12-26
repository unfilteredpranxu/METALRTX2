#include "metalrtx/ui_overlay.hpp"
#include "metalrtx/theme.hpp"

// Every dimension, corner radius, border width, and accessibility trait matches

@implementation MetalRTXText
@end

@implementation MetalRTXPressable {
    void (^_onTap)(void);
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        [self addTarget:self action:@selector(handleTap) forControlEvents:UIControlEventTouchUpInside];
        self.isAccessibilityElement = YES;
        self.accessibilityTraits = UIAccessibilityTraitButton;
    }
    return self;
}

- (void)setTapHandler:(void (^)(void))handler {
    _onTap = [handler copy];
}

- (void)handleTap {
    if (_onTap) _onTap();
}

@end

@implementation MetalRTXIconButton
@end

@implementation MetalRTXTextButton
@end

/// Material 3 Switch (52x48pt touch target, track cornerRadius=16pt).
@implementation MetalRTXSwitch {
    UIView* _track;
    UIView* _thumb;
    BOOL _on;
    void (^_onChange)(BOOL);
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        _track = [[UIView alloc] initWithFrame:CGRectMake(0.0, 8.0, 52.0, 32.0)];
        _track.layer.cornerRadius = 16.0;
        _track.userInteractionEnabled = NO;

        _thumb = [[UIView alloc] initWithFrame:CGRectMake(8.0, 16.0, 16.0, 16.0)];
        _thumb.layer.cornerRadius = 8.0;
        _thumb.userInteractionEnabled = NO;

        [self addSubview:_track];
        [self addSubview:_thumb];

        [self addTarget:self action:@selector(flip) forControlEvents:UIControlEventTouchUpInside];
        self.isAccessibilityElement = YES;
        self.accessibilityTraits = UIAccessibilityTraitButton;

        [NSLayoutConstraint activateConstraints:@[
            [self.widthAnchor constraintEqualToConstant:52.0],
            [self.heightAnchor constraintEqualToConstant:48.0],
        ]];
        [self refreshAppearance];
    }
    return self;
}

- (BOOL)isOn { return _on; }

- (void)setOn:(BOOL)on {
    _on = on;
    [self refreshAppearance];
}

- (void)setChangeHandler:(void (^)(BOOL))handler {
    _onChange = [handler copy];
}

- (void)flip {
    _on = !_on;
    [UIView animateWithDuration:0.15 animations:^{
        [self refreshAppearance];
    }];
    if (_onChange) _onChange(_on);
}

- (void)refreshAppearance {
    if (_on) {
        _track.backgroundColor = metalrtx::theme::primary();
        _track.layer.borderWidth = 0.0;
        _thumb.backgroundColor = metalrtx::theme::surface();
        _thumb.frame = CGRectMake(24.0, 12.0, 24.0, 24.0);
        _thumb.layer.cornerRadius = 12.0;
    } else {
        _track.backgroundColor = metalrtx::theme::surface_highest();
        _track.layer.borderWidth = 2.0;
        _track.layer.borderColor = metalrtx::theme::outline_variant().CGColor;
        _thumb.backgroundColor = metalrtx::theme::on_surface_variant();
        _thumb.frame = CGRectMake(8.0, 16.0, 16.0, 16.0);
        _thumb.layer.cornerRadius = 8.0;
    }
}

@end

/// Material 3 Radio indicator (20x20pt outer circle, 10x10pt inner dot).
@implementation MetalRTXRadio {
    CALayer* _dot;
    BOOL _on;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        self.userInteractionEnabled = NO;
        self.layer.cornerRadius = 10.0;
        self.layer.borderWidth = 2.0;

        _dot = [CALayer layer];
        _dot.frame = CGRectMake(5.0, 5.0, 10.0, 10.0);
        _dot.cornerRadius = 5.0;
        _dot.backgroundColor = metalrtx::theme::primary().CGColor;
        [self.layer addSublayer:_dot];

        [NSLayoutConstraint activateConstraints:@[
            [self.widthAnchor constraintEqualToConstant:20.0],
            [self.heightAnchor constraintEqualToConstant:20.0],
        ]];
        [self setOn:NO];
    }
    return self;
}

- (void)setOn:(BOOL)on {
    _on = on;
    self.layer.borderColor = on ? metalrtx::theme::primary().CGColor
                                : metalrtx::theme::on_surface_variant().CGColor;
    _dot.hidden = !on;
}

- (BOOL)isOn { return _on; }

@end

/// Material 3 stepped slider (48pt height, 2pt track corner radius).
@implementation MetalRTXSlider {
    UISlider* _slider;
    NSInteger _steps;
    NSInteger _lastStep;
    void (^_onChange)(NSInteger);
}

- (instancetype)initWithSteps:(NSInteger)steps step:(NSInteger)step {
    self = [super initWithFrame:CGRectZero];
    if (self) {
        _steps = (steps > 0) ? steps : 1;
        _lastStep = (step < 0) ? 0 : ((step > _steps) ? _steps : step);
        _slider = [[UISlider alloc] init];
        _slider.minimumValue = 0.0f;
        _slider.maximumValue = static_cast<float>(_steps);
        _slider.value = static_cast<float>(_lastStep);
        _slider.minimumTrackTintColor = metalrtx::theme::primary();
        _slider.maximumTrackTintColor = metalrtx::theme::outline_variant();
        _slider.translatesAutoresizingMaskIntoConstraints = NO;
        [_slider addTarget:self action:@selector(sliderChanged:) forControlEvents:UIControlEventValueChanged];
        [self addSubview:_slider];

        [NSLayoutConstraint activateConstraints:@[
            [self.heightAnchor constraintEqualToConstant:48.0],
            [_slider.leadingAnchor constraintEqualToAnchor:self.leadingAnchor],
            [_slider.trailingAnchor constraintEqualToAnchor:self.trailingAnchor],
            [_slider.centerYAnchor constraintEqualToAnchor:self.centerYAnchor],
        ]];
    }
    return self;
}

- (void)setChangeHandler:(void (^)(NSInteger step))handler {
    _onChange = [handler copy];
}

- (void)sliderChanged:(UISlider*)sender {
    NSInteger snapped = static_cast<NSInteger>(lroundf(sender.value));
    if (snapped < 0) snapped = 0;
    if (snapped > _steps) snapped = _steps;
    sender.value = static_cast<float>(snapped);
    if (snapped != _lastStep) {
        _lastStep = snapped;
        if (_onChange) _onChange(snapped);
    }
}

@end

@implementation MetalRTXTabs {
    UIStackView* _stack;
    void (^_onSelect)(NSInteger);
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        _stack = [[UIStackView alloc] init];
        _stack.axis = UILayoutConstraintAxisHorizontal;
        _stack.distribution = UIStackViewDistributionFillEqually;
        _stack.translatesAutoresizingMaskIntoConstraints = NO;
        [self addSubview:_stack];

        [NSLayoutConstraint activateConstraints:@[
            [self.heightAnchor constraintEqualToConstant:48.0],
            [_stack.topAnchor constraintEqualToAnchor:self.topAnchor],
            [_stack.bottomAnchor constraintEqualToAnchor:self.bottomAnchor],
            [_stack.leadingAnchor constraintEqualToAnchor:self.leadingAnchor],
            [_stack.trailingAnchor constraintEqualToAnchor:self.trailingAnchor],
        ]];
    }
    return self;
}

- (void)setNames:(NSArray<NSString*>*)names {
    _names = [names copy];
    for (UIView* v in _stack.arrangedSubviews) {
        [_stack removeArrangedSubview:v];
        [v removeFromSuperview];
    }
    [names enumerateObjectsUsingBlock:^(NSString* title, NSUInteger idx, BOOL* /*stop*/) {
        UIButton* btn = [UIButton buttonWithType:UIButtonTypeSystem];
        [btn setTitle:title forState:UIControlStateNormal];
        btn.titleLabel.font = metalrtx::theme::font(metalrtx::theme::Type::Body);
        btn.tag = static_cast<NSInteger>(idx);
        [btn addTarget:self action:@selector(tabTapped:) forControlEvents:UIControlEventTouchUpInside];
        [_stack addArrangedSubview:btn];
    }];
    [self select:_picked];
}

- (void)setSelectionHandler:(void (^)(NSInteger index))handler {
    _onSelect = [handler copy];
}

- (void)tabTapped:(UIButton*)sender {
    [self select:sender.tag];
    if (_onSelect) _onSelect(sender.tag);
}

- (void)select:(NSInteger)index {
    _picked = index;
    [_stack.arrangedSubviews enumerateObjectsUsingBlock:^(UIView* v, NSUInteger idx, BOOL* /*stop*/) {
        if ([v isKindOfClass:[UIButton class]]) {
            UIButton* btn = static_cast<UIButton*>(v);
            BOOL active = (static_cast<NSInteger>(idx) == index);
            [btn setTitleColor:(active ? metalrtx::theme::on_primary_container()
                                       : metalrtx::theme::on_surface_variant())
                      forState:UIControlStateNormal];
            btn.backgroundColor = active ? metalrtx::theme::primary_container()
                                         : UIColor.clearColor;
        }
    }];
}

@end

@implementation MetalRTXSegments
@end
