#include "metalrtx/theme.hpp"

// Exact Material 3 dark baseline palette decoded from IEEE-754 double constants
// Edit these colors to instantly re-theme the entire overlay UI!
namespace metalrtx::theme {

UIColor* primary() {
    return [UIColor colorWithRed:0.8157 green:0.7373 blue:1.0000 alpha:1.0]; // #D0BCFF
}

UIColor* primary_container() {
    return [UIColor colorWithRed:0.3098 green:0.2157 blue:0.5451 alpha:1.0]; // #4F378B
}

UIColor* on_primary_container() {
    return [UIColor colorWithRed:0.9176 green:0.8667 blue:1.0000 alpha:1.0]; // #EADDFF
}

UIColor* surface() {
    return [UIColor colorWithRed:0.0784 green:0.0706 blue:0.0941 alpha:1.0]; // #141218
}

UIColor* surface_highest() {
    return [UIColor colorWithRed:0.2118 green:0.2039 blue:0.2314 alpha:1.0]; // #36343B
}

UIColor* on_surface_variant() {
    return [UIColor colorWithRed:0.7922 green:0.7686 blue:0.8157 alpha:1.0]; // #CAC4D0
}

UIColor* outline_variant() {
    return [UIColor colorWithRed:0.2863 green:0.2706 blue:0.3098 alpha:1.0]; // #49454F
}

UIColor* error() {
    return [UIColor colorWithRed:0.9490 green:0.7216 blue:0.7098 alpha:1.0]; // #F2B8B5
}

UIColor* fps_good() {
    return [UIColor colorWithRed:0.5000 green:0.8800 blue:0.6300 alpha:1.0]; // #80E0A1
}

UIColor* fps_medium() {
    return [UIColor colorWithRed:1.0000 green:0.7700 blue:0.4200 alpha:1.0]; // #FFC46B
}

UIFont* font(Type type) {
    switch (type) {
        case Type::Title:
            return [UIFont systemFontOfSize:16.0 weight:UIFontWeightMedium];
        case Type::Mono14:
        case Type::MonoAlt:
            return [UIFont monospacedDigitSystemFontOfSize:14.0 weight:UIFontWeightMedium];
        case Type::Caption:
            return [UIFont systemFontOfSize:12.0];
        case Type::Mono12:
            return [UIFont monospacedDigitSystemFontOfSize:12.0 weight:UIFontWeightMedium];
        case Type::Body:
        default:
            return [UIFont systemFontOfSize:14.0];
    }
}

UILabel* text(NSString* string, Type type) {
    UILabel* label = [[UILabel alloc] init];
    label.text = string;
    label.font = font(type);
    label.textColor = on_surface_variant();
    return label;
}

} // namespace metalrtx::theme
