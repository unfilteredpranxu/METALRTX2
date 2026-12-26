#pragma once
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <objc/runtime.h>
#include <mutex>
#include <utility>
#include <vector>

namespace metalrtx {

/// Tracks hooked (Class, original IMP) pairs to avoid double-hooking and allow
/// forwarding calls to the original implementation.
class Hooks {
public:
    void add(Class cls, SEL sel, IMP replacement);
    IMP original_for(id obj) const;
    IMP original_for_class(Class cls) const;

private:
    mutable std::mutex mutex_;
    std::vector<std::pair<Class, IMP>> entries_;
};

/// Installs frame presentation & Metal device/command-buffer/drawable hooks.
void frame_hooks_install();

/// Hooks MTLCommandBuffer and CAMetalDrawable classes discovered at runtime.
void hook_classes(id<MTLDevice> device, id<CAMetalDrawable> drawable);

/// Hook game draw interception (implemented in iris_pipeline / metalrtx::game).
/// Symbol: __ZN5metalrtx15game_draws_hookE...
void game_draws_hook(id<MTLDevice> device, Class commandBufferClass);

} // namespace metalrtx
