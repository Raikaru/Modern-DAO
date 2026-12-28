#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec4 vertexColor;
layout(location = 4) in vec2 lightUV;
layout(push_constant) uniform Object {
    mat4 clip;
    vec4 axes[3];
    vec4 tint;
} obj;
layout(location = 0) out vec2 texCoord;
layout(location = 1) out vec4 color;
layout(location = 2) flat out vec3 surface;
layout(location = 3) out vec2 lightCoord;
void main() {
    gl_Position = obj.clip * vec4(position, 1.0);
    texCoord = uv;
    vec3 n = mat3(obj.axes[0].xyz, obj.axes[1].xyz, obj.axes[2].xyz) * normal;
    surface = vec3(obj.axes[0].w, obj.axes[1].w, obj.axes[2].w);
    lightCoord = lightUV;
    n *= inversesqrt(max(dot(n, n), 1e-10));
    float sun = max(dot(n, normalize(vec3(-0.48, -0.36, 0.8))), 0.0);
    vec3 ambient = vec3(0.46, 0.49, 0.53) * (0.9 + 0.25 * n.z);
    vec3 light = ambient + vec3(0.71, 0.63, 0.50) * sun;
    color = vec4(mix(vec3(1.0), light, obj.tint.w) * obj.tint.rgb, 1.0) * vertexColor;
}
