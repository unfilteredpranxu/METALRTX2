#pragma once
#import <UIKit/UIKit.h>

namespace metalrtx::theme {

enum class Type : int {
    Title   = 0,  // systemFontOfSize:16 weight:UIFontWeightMedium
    Mono14  = 1,  // monospacedDigitSystemFontOfSize:14 weight:UIFontWeightMedium
    Body    = 2,  // systemFontOfSize:14
    Caption = 3,  // systemFontOfSize:12
    MonoAlt = 4,  // monospacedDigitSystemFontOfSize:14 weight:UIFontWeightMedium
    Mono12  = 5,  // monospacedDigitSystemFontOfSize:12 weight:UIFontWeightMedium
};

/// Material 3 dark baseline palette (exact RGB decoded from IEEE-754 constants).
UIColor* primary();               // #D0BCFF
UIColor* primary_container();     // #4F378B
UIColor* on_primary_container();  // #EADDFF
UIColor* surface();               // #141218
UIColor* surface_highest();       // #36343B
UIColor* on_surface_variant();    // #CAC4D0
UIColor* outline_variant();       // #49454F
UIColor* error();                 // #F2B8B5

/// FPS indicator semantic colors from MetalRTXFpsCapsule::showFps:.
UIColor* fps_good();              // #80E0A1 (>= 55 fps)
UIColor* fps_medium();            // #FFC46B (30 .. < 55 fps)

/// Typography helpers.
UIFont* font(Type type);
UILabel* text(NSString* string, Type type);

} // namespace metalrtx::theme
