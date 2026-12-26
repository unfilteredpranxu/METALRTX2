#version 120
uniform vec3 fogColor;
uniform float far;
uniform int renderStage;
varying vec3 place;
varying vec4 glcolor;
void main() {
    vec4 color = glcolor;
    if (renderStage == MC_RENDER_STAGE_SKY) {
        float up = normalize(place).y;
        color.rgb = up > 0.0 ? mix(color.rgb, fogColor, smoothstep(0.0, far, 16.0 / up)) : fogColor;
    }
    gl_FragColor = color;
}
