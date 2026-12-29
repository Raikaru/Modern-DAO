#version 450
layout(constant_id = 0) const bool alphaBlend = false;
layout(location = 0) in vec2 texCoord;
layout(location = 1) in vec4 color;
layout(location = 2) flat in vec3 surface;
layout(location = 3) in vec2 lightCoord;
layout(set = 0, binding = 0) uniform sampler2D diffuse;
layout(set = 1, binding = 0) uniform sampler2D maskA;
layout(set = 2, binding = 0) uniform sampler2D maskB;
layout(set = 3, binding = 0) uniform sampler2D baked;
layout(push_constant) uniform Lighting {
    vec4 sun;
    vec4 direct;
    vec4 ambient;
    vec4 fog;
} env;
layout(location = 0) out vec4 target;

// Two columns of four tiles. The inner 3/4 of each tile is the repeatable
// texture. The rest duplicates edges to keep filtering inside the tile.
vec3 terrain(vec2 uv, float repeats) {
    vec4 left = texture(maskA, uv);
    vec4 right = texture(maskB, uv);
    vec2 tile = vec2(0.5, 0.25);
    vec2 sampleAt = tile * (0.125 + 0.75 * fract(uv * repeats));
    // Use the continuous UV gradient. Taking derivatives after fract()
    // would pick the coarsest mip at the boundary of every repetition.
    vec2 dx = dFdx(uv) * tile * (0.75 * repeats);
    vec2 dy = dFdy(uv) * tile * (0.75 * repeats);
    vec3 mixed = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        vec2 row = sampleAt + vec2(0.0, tile.y * i);
        if (left[i] > 0.0)
            mixed += left[i] * textureGrad(diffuse, row, dx, dy).rgb;
        if (right[i] > 0.0)
            mixed += right[i] * textureGrad(diffuse, row + vec2(tile.x, 0.0), dx, dy).rgb;
    }
    return mixed / max(dot(left + right, vec4(1.0)), 0.001);
}

void main() {
    vec4 base = surface.x > 0.0 ? vec4(terrain(texCoord, surface.x), 1.0) : texture(diffuse, texCoord);
    vec4 lit = base * color;
    if (!alphaBlend && lit.a < 0.40)
        discard;
    if (surface.z > 0.0) {
        vec4 light = texture(baked, lightCoord);
        vec3 bounced = 0.36 + light.rgb * 2.2 + 0.32 * light.a;
        lit.rgb *= mix(vec3(1.0), bounced, surface.z);
    }
    if (surface.y > 0.0) {
        float haze = surface.y / gl_FragCoord.w;
        lit.rgb = mix(lit.rgb, env.fog.rgb, min(env.fog.a, 1.0 - exp(-haze*haze)));
    }
    target = vec4(lit.rgb, alphaBlend ? lit.a : 1.0);
}
