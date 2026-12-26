# MetalRTX

**License:** MIT (see [LICENSE](LICENSE))

iOS ARM64 (`minos 15.0`) **Iris-compatible shader pack loader, zero-regex GLSL translator, Bedrock frame/material classifier, 6-pass `postprocess.metal` pipeline, Metal render-encoder proxy, and Material 3 UIKit overlay** (note: despite the name, there is **no hardware ray tracing** code in this repository).

## Honest Current Status

| Layer | Status |
|---|---|
| **Pure C++17 core & Iris engine (13 modules)** (`pack_math`, `shader_options`, `cache_key`, `zip_reader`, `glsl_preprocessor`, `iris_directives`, `rain_fix`, `atlas_classifier`, `bedrock_frame`, `iris_pipeline`, `iris_translate`, `iris_gles`, `debug_save`) | Zero `std::regex` in hot paths; compiles cleanly with `-Wall -Wextra -Wpedantic -Werror` and passes unit tests (`tests/test_core.cpp`). Includes fixed rain shader (`floor()` cell/cam split, clamped fade, `[-64, +320]` span, `fract()` scroll), RGBA8 atlas tile/water classifier, 16-block chunk-wrapped camera tracking, Nether/End/underwater detection, and exact Bedrock RenderDragon uniform/sampler classification. |
| **Upstream shader compiler bridge** (`glslang` → SPIR-V → `SPIRV-Cross` MSL) | Enabled by default in GitHub Actions CI (`-DMETALRTX_FETCH_UPSTREAM_SHADERS=ON`); produces ~6.4 MB arm64 `MetalRTX.dylib` linking the same Apple system frameworks as standard Metal tweaks. |
| **Material 3 UIKit overlay** (`MetalRTXWindow`, `MetalRTXFpsCapsule`, `MetalRTXTabs`, `MetalRTXContent`, `MetalRTXSlider`, `MetalRTXSwitch`, `MetalRTXMenu`) | Wired and visible in `MetalRTXMenu::viewDidLoad`; all 16 ObjC classes uniquely implemented. Pack taps resolve against `Documents/MetalRTX/packs/` and immediately call `java_packs_install()`. Live sliders write `metalrtx_shadow_distance`, `metalrtx_exposure`, `metalrtx_bloom_strength`, `metalrtx_saturation`, `metalrtx_contrast`, `metalrtx_vignette`, and `metalrtx_auto_exposure`. |
| **Metal GPU renderer & live hooks** (`hooks.mm`, `shader_classifier.mm`, `MetalRTXEncoder`, `MetalRenderer`) | Sets `CAMetalLayer.framebufferOnly = NO`, guards non-2D/MSAA/framebuffer-only drawables, hooks all 3 `presentDrawable:*` selectors (incl. ProMotion `atTime:`/`afterMinimumDuration:`), captures `MTLRenderPipelineReflection` bindings (iOS 16+ `fragmentBindings`/`vertexBindings` with legacy fallback), caches translated MSL per stage, persists pipelines via `MTLBinaryArchive` (`Caches/MetalRTX/pipeline_cache.metallib`), and runs the 6-pass `postprocess.metal` pipeline (skipping bloom when intensity ≤ `0.001`). |
| **Remaining host-specific work** | Reconstructing live Bedrock draw-call replacement/re-encoding (`world_drawn`, `keep_draw`, `mob_program`, `held_item`, chunk/entity vertex decoders, and full `iris_gles_run` pass execution), geometry-shader (`.gsh`) fallbacks, and real iOS device runtime verification inside Minecraft Bedrock Edition. |

## Project Layout

```text
MetalRTX/
├── CMakeLists.txt                     # Cross-platform C++17 core + iOS ARM64 dylib build
├── .github/workflows/build-ios.yml    # GitHub Actions CI (Linux tests + macOS iOS build)
├── include/metalrtx/                  # Public C++17 / Objective-C++ headers
├── src/
│   ├── core/                          # entry.mm, hooks.mm, settings.mm, pack_math.cpp, shader_options.cpp, cache_key.cpp
│   ├── iris/                          # zip_reader.cpp, glsl_preprocessor.cpp, iris_directives.cpp, rain_fix.cpp,
│   │                                  # atlas_classifier.cpp, bedrock_frame.cpp, iris_pipeline.cpp, iris_translate.cpp,
│   │                                  # iris_gles.cpp, debug_save.cpp
│   ├── render/                        # shader_classifier.mm, metalrtx_encoder.mm, metalrtx_renderer.mm, java_packs.mm
│   ├── ui/                            # theme.mm, metalrtx_window.mm, metalrtx_fps_capsule.mm, metalrtx_controls.mm,
│   │                                  # metalrtx_content.mm, metalrtx_menu.mm
│   └── shaders/                       # 8 complete Metal & GLSL utility/fallback shaders
├── tests/test_core.cpp                # Automated C++17 unit tests
├── third_party/README.md              # zlib + glslang / SPIRV-Cross / stb
└── docs/                              # ARCHITECTURE.md, BUILD_IOS.md, UI_CUSTOMIZATION.md
```

## Build & Test

### Linux / macOS (Pure C++17 Core + Tests)
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DMETALRTX_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```

### iOS ARM64 (`MetalRTX.dylib`)
See [docs/BUILD_IOS.md](docs/BUILD_IOS.md) or run `.github/workflows/build-ios.yml` on GitHub Actions.
