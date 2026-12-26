#include "metalrtx/ui_overlay.hpp"
#include "metalrtx/theme.hpp"

/// Displays current FPS & frame time inside a Material 3 pill with color thresholds:
///   >= 55 fps -> #80E0A1 (green)
///   30..54    -> #FFC46B (amber)
///   < 30 fps  -> #F2B8B5 (error red)
@implementation MetalRTXFpsCapsule {
    UILabel* _text;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        self.backgroundColor = metalrtx::theme::surface_highest();
        self.layer.cornerRadius = 12.0;
        self.userInteractionEnabled = NO;

        _text = metalrtx::theme::text(@"-- fps", metalrtx::theme::Type::Mono12);
        _text.translatesAutoresizingMaskIntoConstraints = NO;
        [self addSubview:_text];

        [NSLayoutConstraint activateConstraints:@[
            [_text.topAnchor constraintEqualToAnchor:self.topAnchor constant:6.0],
            [_text.bottomAnchor constraintEqualToAnchor:self.bottomAnchor constant:-6.0],
            [_text.leadingAnchor constraintEqualToAnchor:self.leadingAnchor constant:12.0],
            [_text.trailingAnchor constraintEqualToAnchor:self.trailingAnchor constant:-12.0],
        ]];

        [self showFps:0.0];
    }
    return self;
}

- (void)showFps:(double)fps {
    if (fps <= 0.0) {
        _text.text = @"-- fps";
    } else {
        double ms = 1000.0 / fps;
        _text.text = [NSString stringWithFormat:@"%.0f fps  %.1f ms", fps, ms];
    }

    if (fps >= 55.0) {
        _text.textColor = metalrtx::theme::fps_good();
    } else if (fps >= 30.0) {
        _text.textColor = metalrtx::theme::fps_medium();
    } else {
        _text.textColor = metalrtx::theme::error();
    }
}

@end
