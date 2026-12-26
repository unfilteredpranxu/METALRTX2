#pragma once
#import <Foundation/Foundation.h>
#import <os/log.h>

namespace metalrtx {

/// Returns the shared os_log handle used across metalRTX.
os_log_t log();

/// Called by metalrtx_start() in crash-safe order (pack loading runs async).
void settings_load();
bool is_renderer_enabled();
void set_renderer_enabled(bool enabled);
void java_packs_install();
NSString* java_pack_status();
NSArray<NSString*>* java_pack_option_lines();
BOOL java_pack_set_option(NSString* optionId, float value);
void frame_hooks_install();
void menu_install();

} // namespace metalrtx
