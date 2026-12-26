#import <Foundation/Foundation.h>
#import <os/log.h>
#include "metalrtx/modules.hpp"

namespace metalrtx {

os_log_t log() {
    static os_log_t handle = os_log_create("dev.metalrtx.runtime", "runtime");
    return handle;
}

} // namespace metalrtx

__attribute__((constructor))
static void metalrtx_start(void) {
    @autoreleasepool {
        NSBundle* bundle = [NSBundle mainBundle];
        NSDictionary* info = [bundle infoDictionary];
#ifdef METALRTX_ENABLE_LOGGING
        os_log_info(metalrtx::log(),
                    "MetalRTX %{public}s in %{public}@ %{public}@ (%{public}@)",
                    "0.1.0",
                    bundle.bundleIdentifier,
                    info[@"CFBundleShortVersionString"],
                    info[@"CFBundleVersion"]);
#else
        (void)info;
#endif
        metalrtx::settings_load();        // 0x000436f0
        metalrtx::java_packs_install();   // 0x00014abc
        metalrtx::frame_hooks_install();  // 0x00008244
        metalrtx::menu_install();         // 0x0003c8c4
    }
}
