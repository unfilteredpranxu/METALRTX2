#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace metalrtx_iris {

struct IrisGles;
struct IrisFiles;
struct IrisFrameInputs;
struct IrisLoaded;
struct IrisUniforms;
struct IrisTarget;
struct LoadedProgram;
struct MetalProgram;
struct BlockTextures;
struct AtlasMatch;
struct AtlasCells;
struct HeldPicture;
struct Properties;

} // namespace metalrtx_iris

namespace metalrtx_windows {

struct PackFrameConstants;
void log_line(const char* fmt, ...);

} // namespace metalrtx_windows
