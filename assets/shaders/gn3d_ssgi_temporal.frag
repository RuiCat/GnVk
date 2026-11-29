#version 450
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — SSGI 时空去噪（半分辨率，P3）                 ║
// ║  空域 5×5 双边 + 相机重投影时域累积 + 邻域钳制防鬼影     ║
// ╚══════════════════════════════════════════════════════════╝
// 与 gn3d_ssgi_denoise.frag 的空域核逐字一致；额外读上一帧 resolved（history）
// 做时域混合。push constant 传当前 invViewProj + 上一帧 viewProj 用于重投影。
// 输出写入 ping-pong history[cur]，CPU 再 copy 到固定 ssgiDenoised（延迟 binding 13 不变）。

layout(location = 0) in vec2 fragUV;
layout(location = 0) out vec4 outColor;

layout(binding = 0, set = 0) uniform sampler2D rawSsgiTex;  // RGBA16F 当前帧原始 SSGI
layout(binding = 1, set = 0) uniform sampler2D gDepthTex;   // D32（全分辨率）
layout(binding = 2, set = 0) uniform sampler2D gNormalTex;  // RGBA16F（全分辨率）
layout(binding = 3, set = 0) uniform sampler2D historyTex;  // RGBA16F 上一帧 resolved
layout(binding = 4, set = 0) uniform SsgiUBO {              // 160 B，与 sSSGI_UBO 一致
    mat4 viewProj;
    mat4 invViewProj;
    vec4 params;
    vec4 screen;
} ssgi;

layout(push_constant) uniform TemporalPC {
    mat4 prevViewProj;    // 上一帧 VP（世界→上一帧裁剪）
    float historyValid;   // 0=首帧/失效，直接用空域结果
    float blend;          // 时域权重（history 占比，默认 0.8）
} pc;

void main() {
    vec2 texel = 1.0 / vec2(textureSize(rawSsgiTex, 0));
    float centerDepth = texture(gDepthTex, fragUV).r;
    vec3 centerNormal = normalize(texture(gNormalTex, fragUV).rgb * 2.0 - 1.0);

    // ── 空域 5×5 双边（与 gn3d_ssgi_denoise.frag 同式）──
    vec3 sum = vec3(0.0);
    float weightSum = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            vec2 uv = fragUV + vec2(float(x), float(y)) * texel;
            float sampleDepth = texture(gDepthTex, uv).r;
            vec3 sampleNormal = normalize(texture(gNormalTex, uv).rgb * 2.0 - 1.0);
            vec3 sampleRadiance = texture(rawSsgiTex, uv).rgb;
            float depthWeight = 1.0 / (1.0 + abs(sampleDepth - centerDepth) * 1000.0);
            float normalWeight = 0.5 + 0.5 * max(dot(sampleNormal, centerNormal), 0.0);
            float spatialWeight = 1.0 / (1.0 + 0.15 * float(x * x + y * y));
            float weight = depthWeight * normalWeight * spatialWeight;
            sum += sampleRadiance * weight;
            weightSum += weight;
        }
    }
    vec3 spatial = weightSum > 1e-6 ? sum / weightSum : texture(rawSsgiTex, fragUV).rgb;

    // ── 时域累积：深度→世界→上一帧裁剪→prevUV，取 history 混合 ──
    vec3 resolved = spatial;
    if (pc.historyValid > 0.5 && centerDepth < 0.9999) {
        vec4 clip = vec4(fragUV * 2.0 - 1.0, centerDepth, 1.0);
        vec4 world = ssgi.invViewProj * clip;
        if (abs(world.w) > 1e-6) {
            world.xyz /= world.w;
            vec4 prevClip = pc.prevViewProj * vec4(world.xyz, 1.0);
            if (prevClip.w > 1e-6) {
                vec2 prevUV = (prevClip.xy / prevClip.w) * 0.5 + 0.5;
                if (all(greaterThanEqual(prevUV, vec2(0.0))) &&
                    all(lessThanEqual(prevUV, vec2(1.0)))) {
                    vec3 hist = texture(historyTex, prevUV).rgb;
                    // 邻域钳制：把 history 钳到当前空域 3×3 邻域 [min,max]，压制鬼影/firefly。
                    vec3 mn = vec3(1e30), mx = vec3(-1e30);
                    for (int yy = -1; yy <= 1; ++yy) {
                        for (int xx = -1; xx <= 1; ++xx) {
                            vec3 s = texture(rawSsgiTex, fragUV + vec2(float(xx), float(yy)) * texel).rgb;
                            mn = min(mn, s);
                            mx = max(mx, s);
                        }
                    }
                    hist = clamp(hist, mn, mx);
                    resolved = mix(spatial, hist, clamp(pc.blend, 0.0, 0.95));
                }
            }
        }
    }
    outColor = vec4(resolved, 1.0);
}
