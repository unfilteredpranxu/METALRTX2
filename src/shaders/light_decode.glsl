#version 320 es
precision highp float;
precision highp int;
vec4 cover_pack(float top, float under, int light, int through) {
    uint t = uint(clamp((top + 512.0) * 4.0 + 0.5, 0.0, 4095.0));
    uint u = uint(clamp((under + 512.0) * 4.0 + 0.5, 0.0, 4095.0));
    return vec4(float(t & 255u), float((t >> 8) | ((u & 15u) << 4)), float(u >> 4), float(uint(clamp(light, 0, 15)) | (uint(clamp(through, 0, 15)) << 4))) / 255.0;
}
void cover_unpack(vec4 texel, out float top, out float under, out int light, out int through) {
    uvec4 cell = uvec4(texel * 255.0 + 0.5);
    top = float(cell.r | ((cell.g & 15u) << 8)) * 0.25 - 512.0;
    under = float((cell.g >> 4) | (cell.b << 4)) * 0.25 - 512.0;
    light = int(cell.a & 15u);
    through = int(cell.a >> 4);
}
