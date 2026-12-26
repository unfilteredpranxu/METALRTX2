#version 320 es
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
layout(std430, binding = 0) readonly buffer From { uint held[]; };
layout(std430, binding = 1) writeonly buffer Counts { uint counts[3]; };
layout(location = 0) uniform highp uint at;  // in numbers
layout(location = 1) uniform highp uvec3 split;
layout(location = 2) uniform highp float most;  // groups in all
void main() {
    uvec3 groups = min(uvec3(held[at], held[at + 1u], held[at + 2u]), uvec3(65535u));
    if (float(groups.x) * float(groups.y) * float(groups.z) > most) groups = uvec3(0u);
    groups = min(groups * split, uvec3(65535u));
    counts[0] = groups.x;
    counts[1] = groups.y;
    counts[2] = groups.z;
}
