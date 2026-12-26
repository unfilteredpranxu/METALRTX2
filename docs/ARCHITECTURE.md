# Architecture

**Creator:** Jordan (`Copyright (c) 2026 Jordan`)

## Modules

### `src/core/`
- `entry.mm` — Library constructor (`metalrtx_start`) initializing logging (`dev.metalrtx.runtime`), settings, shader pack loading, frame hooks, and the overlay menu.
- `hooks.mm` — Thread-safe Objective-C method swizzler (`metalrtx::Hooks`) hooking `CAMetalLayer.nextDrawable`, `MTLCommandBuffer` commit/present methods, and `CAMetalDrawable` present methods.
- `settings.mm` — Loads and clamps user preferences from `NSUserDefaults` (`metalrtx_*` keys, `metalrtx_renderer_enabled`).
- `pack_math.cpp` — Column-major 4×4 matrix helpers (`mat4_identity`, aliasing-safe `mat4_multiply`, adjugate `mat4_invert`) and NaN/Inf-safe `sanitize_setting_float`.
- `shader_options.cpp` — Iris `.properties` parser & serializer (`ShaderOptionStore`).
- `cache_key.cpp` — Deterministic 64-bit FNV-1a cache key builder (`CacheKeyBuilder`).

### `src/iris/`
- `zip_reader.cpp` — Pure C++17 `.zip` reader backed by `zlib` (stored + deflated entries, 64 MB per-entry safety cap).
- `glsl_preprocessor.cpp` — Comment stripping, `#define` (object & function macros), `#undef`, `#ifdef`/`#ifndef`/`#if`/`#elif`/`#else`/`#endif`, and `#include` resolver callback.
- `iris_pipeline.cpp` — Directory & `.zip` pack loader (`load_iris_pack_directory`, `load_iris_pack_zip`) and `plan_pipeline()` across 34 canonical Iris stages plus numbered passes `1..15`.
- `iris_translate.cpp` — Legacy GLSL → `320 es` normalizer, uniform/sampler extraction, and optional `glslang` → SPIR-V → `SPIRV-Cross` (`CompilerMSL` iOS 2.4) compilation bridge.
- `iris_gles.cpp` — `IrisUniforms` registry and `IrisGles` ping-pong `colortex0..15` frame pass scheduler.
- `debug_save.cpp` — Atomic temp-file-and-rename `DebugSaver` for shader dumps and pipeline plans.

### `src/render/`
- `metalrtx_encoder.mm` — Full state-tracking `MTLRenderCommandEncoder` proxy (`MetalRTXEncoder`) capturing 31 buffer/offset slots, 31 texture slots, 16 sampler slots, viewports, scissors, rasterizer/blend/stencil state, per-pipeline `MetalRTXFacts` associated objects, and routing all 6 draw calls through a unified `GameDraw` struct.
- `java_packs.mm` — Scans `Documents/MetalRTX/packs/` and loads saved directory or `.zip` shader packs from `NSUserDefaults`.

### `src/ui/`
- `theme.mm` — Material 3 dark baseline palette and typography (`16` / `14` / `12` pt).
- `metalrtx_window.mm` — Transparent overlay `UIWindow` passing unhandled touches through to the host app.
- `metalrtx_fps_capsule.mm` — Floating FPS & frame-time capsule (`>= 55` green, `30..54` amber, `< 30` red).
- `metalrtx_controls.mm` — `MetalRTXPressable`, `MetalRTXSwitch` (`52×48pt`), `MetalRTXRadio` (`20×20pt`), `MetalRTXSlider` (`48pt`), `MetalRTXTabs` (`48pt`), and label/button subclasses.
- `metalrtx_content.mm` — Scrollable pack browser and renderer settings view backed by `NSUserDefaults`.
- `metalrtx_menu.mm` — `menu_install()` scene lifecycle observer and `MetalRTXMenu` view controller (`UIDocumentPickerDelegate`).
