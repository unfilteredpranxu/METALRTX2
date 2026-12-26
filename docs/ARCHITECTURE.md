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

### `src/iris/` (22 pure C++17 modules total with `src/core/`)
- `zip_reader.cpp` — Pure C++17 `.zip` reader backed by `zlib` (stored + deflated, `__MACOSX/`/`.DS_Store` skipped, Zip64 guard, 64 MB per-entry safety cap).
- `glsl_preprocessor.cpp` — Comment stripping, `\` line continuation, `#define` (object & function macros), `#undef`, `#ifdef`/`#ifndef`/`#if`/`#elif`/`#else`/`#endif`, and `/lib/` + relative `../` `#include` resolver.
- `iris_directives.cpp` — Zero-regex `DRAWBUFFERS` / `RENDERTARGETS` and `const` directive parser (`shadowMapResolution`, `shadowDistance`, `colortex*Format`, `colortex*MipmapEnabled`, `wetnessHalflife`, `generateShadowMipmap`).
- `rain_fix.cpp` — Fixed rain vertex math (`floor()` cell split, clamped radial fade, `[-64, +320]` span, `fract()` scroll, vertical UV sign).
- `atlas_classifier.cpp` — RGBA8 tile flags and water-vs-Nether-portal tint heuristic.
- `bedrock_frame.cpp` — 16-block chunk-wrapped camera tracker, Nether 7-frame fog debounce, End 30-frame sky hysteresis, underwater detection, sky-luma smoothstep, `is_perspective_projection()` camera filter, and RenderDragon symbol classifier.
- `metal_translator.cpp` — `std140` loose-uniform packer (`MLPlainUniforms`), `fill_plain_uniform_buffer()`, `find_msl_uniform_buffer_slot()`, iOS 16-sampler sharing, and FNV-1a checksummed atomic program cache.
- `draw_capture.cpp` — Pre-draw validation guards and bounded 16,384-draw `FrameDrawLedger`.
- `pack_options_ui.cpp` — `PackOptionsModel` (`§`-code stripping, `#profile`, `toggle`/`steps`/`choice`, `java.apply`).
- `pbr_atlas.cpp` — 51 Bedrock↔Java texture aliases, `.texture_set.json` parser, LabPBR 1.3 `_n`/`_s` baker, perceptual tile hash, and `stb_image` RGBA8 decoder.
- `iris_block_entity.cpp` — Overflow-safe quad index expansion, vertex layout bounds validator, and mob/banner/glint/overlay MSL wrapper generator.
- `iris_program_exec.cpp` — Pre-draw binding validator and GL-to-`ColortexFormat` enum table.
- `iris_expr.cpp` — Safe recursive-descent evaluator for `shaders.properties` `uniform.*` / `variable.*` expressions (`if()`, `smooth()`, `clamp()`, trig, div-zero/NaN guards).
- `shadow_and_world.cpp` — Texel-snapped ortho shadow matrices, deterministic 256×256 tileable noise, derived sky/fog estimators, MRT ping-pong resolver, and canonical 25-key block-state rule matcher.
- `world_replay.cpp` — Bounded `WorldDrawQueue` partitioning captured draws into ordered `shadow` and `gbuffers_*` batches.
- `iris_pipeline.cpp` — Directory & `.zip` pack loader and dimension-aware (`world0/`/`world-1/`/`world1/`) `plan_pipeline()` with strict phase & numeric pass sorting.
- `iris_translate.cpp` — Zero-regex legacy GLSL → Vulkan-ready `320 es` normalizer (comma-separated uniform/varying splitting, leading `flat varying`, deterministic `.vsh`/`.fsh` varying location matching, `sampler2DShadow`, compute stage guard) and `glslang` → SPIR-V → `SPIRV-Cross` MSL bridge.
- `iris_gles.cpp` — `IrisUniforms` (including Iris 1.7+ fields + `IrisExpressionStore`) and `IrisGles` ping-pong `colortex0..15` frame pass scheduler.
- `debug_save.cpp` — Atomic temp-file-and-rename `DebugSaver` for shader dumps and pipeline plans.

### `src/render/`
- `auto_logger.mm` — Automatic rotating file logger (`Documents/MetalRTX/logs/metalrtx_latest.log`) and periodic `frame_dump.txt` snapshot writer.
- `shader_classifier.mm` — Hooks `newLibraryWithSource:*` and parses iOS 16+ `MTLBinding` / legacy `MTLArgument` reflection for exact Bedrock `_mtl_u` camera/fog/time struct member offsets.
- `metalrtx_encoder.mm` — Full state-tracking `MTLRenderCommandEncoder` proxy (`MetalRTXEncoder`) filtering orthographic/UI `_mtl_u` draws via `is_perspective_projection()`, validating all draws, and updating `FrameDrawLedger`.
- `metalrtx_renderer.mm` — Live 6-pass `postprocess.metal` pipeline (cached `NSUserDefaults` look), `MTLBinaryArchive`, live `colortex0..15` / `depthtex0..2` / `shadowtex0..1` / `shadowcolor0..1` / `noisetex` / 1×1 neutral fallback textures, `sampler2DShadow` compare sampler, race-free inline `setFragmentBytes:` for `MLPlainUniforms`, dimension-switching replanning, MRT `colorAttachments[0..7]`, `MTLComputePipelineState` cache, and world/compute translation diagnostics.
- `java_packs.mm` — Async pack loader (`Documents/MetalRTX/packs/`) with function-local static singletons, generation cancellation, and pack-option override persistence on reload.

### `src/ui/`
- `theme.mm` — Material 3 dark baseline palette and typography (`16` / `14` / `12` pt).
- `metalrtx_window.mm` — Transparent overlay `UIWindow` passing unhandled touches through to the host app.
- `metalrtx_fps_capsule.mm` — Floating FPS & frame-time capsule (`>= 55` green, `30..54` amber, `< 30` red).
- `metalrtx_controls.mm` — `MetalRTXPressable`, `MetalRTXSwitch` (`52×48pt`), `MetalRTXRadio` (`20×20pt`), `MetalRTXSlider` (`48pt`), `MetalRTXTabs` (`48pt`), and label/button subclasses.
- `metalrtx_content.mm` — Scrollable pack browser and renderer settings view backed by `NSUserDefaults`.
- `metalrtx_menu.mm` — `menu_install()` scene lifecycle observer and `MetalRTXMenu` view controller (`UIDocumentPickerDelegate`).
