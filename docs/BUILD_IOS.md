# Building for iOS ARM64

## Option 1: GitHub Actions (No Mac Required)
Push the `MetalRTX/` directory to a GitHub repository. The included workflow `.github/workflows/build-ios.yml` automatically:
1. Installs `zlib1g-dev`, builds `metalrtx_core`, and runs `ctest` unit tests on `ubuntu-latest`.
2. Configures CMake with Xcode for iOS 15.0+ ARM64 on `macos-15` (selectable via `macos_runner` dropdown: `macos-15`, `macos-15-intel`, `macos-latest`).
3. Builds Release `MetalRTX.dylib`, ad-hoc signs it (`codesign -f -s -`), inspects Mach-O dependencies, and uploads `MetalRTX-ios-arm64` as a downloadable workflow artifact.

Use **Run workflow → `fetch_upstream_shaders: true`** (the default) to fetch and link upstream `glslang`, `SPIRV-Cross`, and `stb_image`.

## Option 2: Local macOS + Xcode
```bash
cmake -B build-ios -G Xcode \
  -DCMAKE_SYSTEM_NAME=iOS \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO \
  -DMETALRTX_BUILD_TESTS=OFF \
  -DMETALRTX_ENABLE_UI=ON \
  -DMETALRTX_ENABLE_LOGGING=ON \
  -DMETALRTX_FETCH_UPSTREAM_SHADERS=OFF

cmake --build build-ios --config Release -- -sdk iphoneos CODE_SIGNING_ALLOWED=NO
codesign -f -s - "$(find build-ios -name '*MetalRTX*.dylib' -type f | head -n 1)"
```
Pass `-DMETALRTX_FETCH_UPSTREAM_SHADERS=ON` to enable `glslang` + `SPIRV-Cross` MSL compilation inside `src/iris/iris_translate.cpp`.
