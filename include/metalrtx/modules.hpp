#pragma once
#import <os/log.h>

namespace metalrtx {

/// Returns the shared os_log handle used across metalRTX.
os_log_t log();

/// Called by metalrtx_start() in exact order:
///   1. settings_load()
///   2. java_packs_install()
///   3. frame_hooks_install()
///   4. menu_install()
void settings_load();
bool is_renderer_enabled();
void set_renderer_enabled(bool enabled);
void java_packs_install();
void frame_hooks_install();
void menu_install();

} // namespace metalrtx
