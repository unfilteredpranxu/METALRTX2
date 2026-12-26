# MetalRTX

**License:** MIT (see [LICENSE](LICENSE))

iOS ARM64 (`minos 15.0`) **Iris-compatible shader pack loader, GLSL preprocessor, pipeline planner, Metal render-encoder proxy, and Material 3 UIKit overlay** (note: despite the name, there is **no hardware ray tracing** code in this repository).

## Honest Current Status

| Layer | Status |
|---|---|
| **Pure C++17 core & Iris engine (10 modules)** (`pack_math`, `shader_options`, `cache_key`, `zip_reader`, `glsl_preprocessor`, `iris_directives`, `iris_pipeline`, `iris_translate`, `iris_gles`, `debug_save`) | Compiles with `-Wall -Wextra -Wpedantic -Werror` and passes unit tests (`tests/test_core.cpp`), including `DRAWBUFFERS`/`RENDERTARGETS`/`const` directives, `IrisFrameUniforms` (`std140`), and legacy GLSL + Iris attribute rewriting (`gl_Vertex`, `ftransform()`, `mc_Entity`, `at_tangent`, `at_midBlock`, `gl_FragData[N]`). |
| **Upstream shader compiler bridge** (`glslang` → SPIR-V → `SPIRV-Cross` MSL) | Optional behind `-DMETALRTX_FETCH_UPSTREAM_SHADERS=ON` (not yet CI-tested on macOS). |
| **Material 3 UIKit overlay** (`MetalRTXWindow`, `MetalRTXFpsCapsule` with `CADisplayLink`, `MetalRTX` toggle pill, `MetalRTXTabs` wired to `MetalRTXContent`, live renderer toggle calling `set_renderer_enabled()`) | Wired and visible in `MetalRTXMenu::viewDidLoad`; all 16 ObjC classes uniquely implemented. |
| **Metal GPU renderer & live hooks** (`hooks.mm`, `MetalRTXEncoder`, `MetalRenderer`) | `game_draws_hook` swizzles `MTLDevice` pipeline/depth/texture methods and `-[MTLCommandBuffer renderCommandEncoderWithDescriptor:]` (preserving depth storeAction and wrapping encoders in `MetalRTXEncoder` when enabled). `MetalRenderer` allocates `colortex0..15` ping-pong pairs with parsed `MTLPixelFormat`/mipmaps, `depthtex0..2`, `shadowtex0..1`, triple-buffered `IrisFrameUniforms`, and executes deferred/composite/final fullscreen passes via `presentDrawable:`. |
| **Remaining host-specific work** | Supplying live host-app camera/world matrices into `FrameInputs`, geometry-shader (`.gsh`) fallbacks (Metal has no `.gsh`), and iOS device validation on a Java Edition launcher vs Bedrock (Bedrock uses different vertex layouts than Java's `mc_Entity`/lightmap attributes). |

## Project Layout

```text
MetalRTX/
├── CMakeLists.txt                     # Cross-platform C++17 core + iOS ARM64 dylib build
├── .github/workflows/build-ios.yml    # GitHub Actions CI (Linux tests + macOS iOS build)
├── include/metalrtx/                  # Public C++17 / Objective-C++ headers
├── src/
│   ├── core/                          # entry.mm, hooks.mm, settings.mm, pack_math.cpp, shader_options.cpp, cache_key.cpp
│   ├── iris/                          # zip_reader.cpp, glsl_preprocessor.cpp, iris_pipeline.cpp, iris_translate.cpp, iris_gles.cpp, debug_save.cpp
│   ├── render/                        # metalrtx_encoder.mm, java_packs.mm
│   ├── ui/                            # theme.mm, metalrtx_window.mm, metalrtx_fps_capsule.mm, metalrtx_controls.mm, metalrtx_content.mm, metalrtx_menu.mm
│   └── shaders/                       # 8 complete Metal & GLSL utility/fallback shaders
├── tests/test_core.cpp                # Automated C++17 unit tests
├── third_party/README.md              # zlib + optional glslang / SPIRV-Cross / stb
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
