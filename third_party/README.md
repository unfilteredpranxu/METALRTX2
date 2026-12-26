# Third-Party Dependencies

## Always Required
- **`zlib`** (`ZLIB::ZLIB` / `-lz`) — used by `src/iris/zip_reader.cpp` to read stored and deflated `.zip` shader packs.

## Optional (Enabled via `-DMETALRTX_FETCH_UPSTREAM_SHADERS=ON`)
When enabled, CMake `FetchContent` pulls these upstream open-source libraries directly from GitHub:
- **[SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross)** (Apache-2.0 / MIT) — SPIR-V to Metal Shading Language (`CompilerMSL`)
- **[glslang](https://github.com/KhronosGroup/glslang)** (BSD-3-Clause / Apache-2.0 / Khronos) — GLSL to SPIR-V frontend
- **[stb](https://github.com/nothings/stb)** (`stb_image.h`, MIT / Public Domain) — image decoding helper
