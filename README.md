# MetalRTX

**License:** MIT (see [LICENSE](LICENSE))

iOS ARM64 (`minos 15.0`) **Iris-compatible shader pack loader, zero-regex GLSL translator with `std140` packer & 16-sampler sharing, Bedrock frame/material classifier, bounded validated draw ledger, 6-pass `postprocess.metal` pipeline, Metal render-encoder proxy, and Material 3 UIKit overlay** (note: despite the name, there is **no hardware ray tracing** code in this repository).

## Honest Current Status

| Layer | Status |
|---|---|
| **Pure C++17 core & Iris engine (22 modules)** (`pack_math`, `shader_options`, `cache_key`, `zip_reader`, `glsl_preprocessor`, `iris_directives`, `rain_fix`, `atlas_classifier`, `bedrock_frame`, `metal_translator`, `draw_capture`, `pack_options_ui`, `pbr_atlas`, `iris_block_entity`, `iris_program_exec`, `iris_expr`, `shadow_and_world`, `world_replay`, `iris_pipeline`, `iris_translate`, `iris_gles`, `debug_save`) | Zero `std::regex`; compiles cleanly with `-Wall -Wextra -Wpedantic -Werror` and passes unit tests (`tests/test_core.cpp`, Milestones 1–13). Includes multi-line `\` `#define` & relative `../` `#include` resolver, pack-option macro override injection (persisted on Apply), strict Iris pass ordering (`deferred` → `composite0..15` → `final`), dimension-aware `world0/`/`world-1/`/`world1/` stage lookup, `__MACOSX/` zip filtering, comma-separated uniform/varying splitting, leading `flat varying` parsing, deterministic `.vsh`/`.fsh` varying location matching, extended Iris 1.7+ uniforms + `IrisExpressionStore` (`uniform.*`/`variable.*`, `smooth()`, `if()`), `camera_lens` perspective filter, `MLIrisUniforms`/`MLPlainUniforms` exact MSL buffer-slot resolution + race-free inline `setFragmentBytes:`, `sampler2DShadow` compare sampler, `WorldDrawQueue` batching, LabPBR 1.3 `_n`/`_s` baker, fixed rain shader, and `PackOptionsModel`. |
| **Upstream shader compiler bridge** (`glslang` → SPIR-V → `SPIRV-Cross` MSL) | Enabled by default in GitHub Actions CI (`-DMETALRTX_FETCH_UPSTREAM_SHADERS=ON` on `macos-15`); produces a ~6.0 MB arm64 `MetalRTX.dylib` linking the same Apple system frameworks as standard Metal tweaks. |
| **Material 3 UIKit overlay** (`MetalRTXWindow`, `MetalRTXFpsCapsule`, `MetalRTXTabs`, `MetalRTXContent`, `MetalRTXSlider`, `MetalRTXSwitch`, `MetalRTXMenu`) | All 16 ObjC classes match the original `__objc_classlist` (`0x80`) / `__objc_data` (`0x500`) footprint. Pack browser shows live async status (`loading...` / `running` / `failed`), resolves filenames against `Documents/MetalRTX/packs/`, renders `Pack Options` (`toggle`, `steps`/`#profile`, `choice`) + `Apply Pack Options`, live grading/bloom/exposure/shadow sliders, and `Tonemapper` selector (`Reinhard` / `ACES` / `AgX` / `PBR Neutral`). |
| **Crash-safety, Metal hooks & auto-logger** (`entry.mm`, `hooks.mm`, `auto_logger.mm`, `shader_classifier.mm`, `MetalRTXEncoder`, `MetalRenderer`) | Pack loading runs asynchronously off the constructor thread (prevents iOS launch watchdog `0x8badf00d`). RAII re-entry guard + `try/catch (...)` boundaries prevent C++ exceptions from unwinding into Metal/UIKit. `MetalRTXEncoder` filters orthographic/UI draws via `is_perspective_projection()`, validates every draw before forwarding, and caps `FrameDrawLedger` at 16,384 entries without retaining Metal buffers across frames. `MetalRenderer` allocates 1×1 neutral fallback textures (`lightmap`, `normals`, `specular`, `shadowcolor`), `MTLComputePipelineState` caching + `.csh` diagnostics, `CAMetalLayer.framebufferOnly = NO`, ProMotion `presentDrawable:*` hooks, iOS 16+ `MTLBinding` reflection, `MTLBinaryArchive`, and automatic logs at `Documents/MetalRTX/logs/metalrtx_latest.log` + `frame_dump.txt`. |
| **Remaining gap to original 8.37 MB `.dylib`** | On-device iPad debugging against real `BSL_v10.1.10.zip` logs (`metalrtx_latest.log` + `frame_dump.txt`), plus the ~1.48 MB `__text` delta consisting of full Bedrock draw-call replacement/re-encoding (`world_drawn`, `keep_draw`, `mob_program`, `held_item`, chunk/entity vertex decoders, and full multi-pass world geometry replay) and unstripped symbol data. This repository never pads binary size artificially. |

## Project Layout

```text
MetalRTX/
├── CMakeLists.txt                     # Cross-platform C++17 core + iOS ARM64 dylib build
├── .github/workflows/build-ios.yml    # GitHub Actions CI (Linux tests + macOS iOS build)
├── include/metalrtx/                  # Public C++17 / Objective-C++ headers
├── src/
│   ├── core/                          # entry.mm, hooks.mm, settings.mm, pack_math.cpp, shader_options.cpp, cache_key.cpp
│   ├── iris/                          # zip_reader, glsl_preprocessor, iris_directives, rain_fix, atlas_classifier,
│   │                                  # bedrock_frame, metal_translator, draw_capture, pack_options_ui,
│   │                                  # iris_pipeline, iris_translate, iris_gles, debug_save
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
