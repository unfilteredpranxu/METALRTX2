#version 120
uniform mat4 gbufferModelViewInverse;
varying vec3 place;
varying vec4 glcolor;
void main() {
    vec4 view = gl_ModelViewMatrix * gl_Vertex;
    gl_Position = gl_ProjectionMatrix * view;
    place = mat3(gbufferModelViewInverse) * view.xyz;
    glcolor = gl_Color;
}
