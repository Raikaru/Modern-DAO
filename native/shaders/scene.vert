#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec4 vertexColor;
layout(location = 4) in vec2 lightUV;
layout(location = 5) in mat4 clip;
layout(location = 9) in vec4 axes[3];
layout(location = 12) in vec4 tint;
layout(push_constant) uniform Lighting {
    vec4 sun;
    vec4 direct;
    vec4 ambient;
    vec4 fog;
} env;
layout(location = 0) out vec2 texCoord;
layout(location = 1) out vec4 color;
layout(location = 2) flat out vec3 surface;
layout(location = 3) out vec2 lightCoord;
void main() {
    gl_Position = clip * vec4(position, 1.0);
    texCoord = uv;
    vec3 n = mat3(axes[0].xyz, axes[1].xyz, axes[2].xyz) * normal;
    surface = vec3(axes[0].w, axes[1].w, axes[2].w);
    lightCoord = lightUV;
    n *= inversesqrt(max(dot(n, n), 1e-10));
    float sun = max(dot(n, normalize(env.sun.xyz)), 0.0);
    vec3 ambient = env.ambient.rgb * (0.9 + 0.25 * n.z);
    vec3 light = ambient + env.direct.rgb * sun;
    color = vec4(mix(vec3(1.0), light, tint.w) * tint.rgb, 1.0) * vertexColor;
}
