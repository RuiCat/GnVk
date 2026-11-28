// skyNight.glsl — 夜空层共享函数（SKY_PIPELINE_PLAN P2–P4）。
//
// 被 gn3d_skybox.frag include（天空主 pass 与环境烘焙共用同一 shader）。
// 绑定：set0 binding 4 = 星图 samplerCube（赤道系烘焙，见 starCatalog.cpp）、
//       binding 5 = NightSkyUBO（160 B，与 GNg::sNIGHT_SKY_PARAMS 逐字段一致）。
// 输出为线性 HDR 辐亮度，与 L4 sky-view LUT 同域；曝光由 composite 统一施加。
// 消光：星空/银河/月亮/极光均乘透射率 LUT（近地平线变暗变红，真实大气消光）。

layout(binding = 4, set = 0) uniform samplerCube starMap;
layout(binding = 5, set = 0) uniform NightSkyUBO {
    vec4 aWorldToEq0;  // 世界→赤道采样矩阵行 0
    vec4 aWorldToEq1;  // 行 1
    vec4 aWorldToEq2;  // 行 2
    vec4 aNight;       // x=nightVis, y=星亮度倍率, z=银河倍率, w=闪烁时间
    vec4 aMoon;        // xyz=月亮方向, w=月盘辐亮度
    vec4 aMoon2;       // x=照亮比, y=地照, z=角半径(rad), w=月光washout
    vec4 aAurora;      // x=强度, y=时间, z=漂移速度, w=帘幕尺度
    vec4 aSun;         // xyz=太阳方向（月面光照）
    vec4 aCamera;      // xyz=相机世界位置, w=高度归一化
    vec4 aFlags;       // x=overcast, y=enable, z=地面半径(m)
} night;

// ── 噪声工具（值噪声 + FBM；确定性 hash，无纹理依赖）──
float nightHash11(float p) {
    p = fract(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return fract(p);
}
float nightHash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y) * p.z);
}
float nightNoise2(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = nightHash11(i.x + i.y * 57.0);
    float b = nightHash11(i.x + 1.0 + i.y * 57.0);
    float c = nightHash11(i.x + (i.y + 1.0) * 57.0);
    float d = nightHash11(i.x + 1.0 + (i.y + 1.0) * 57.0);
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float nightNoise3(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = nightHash31(i);
    float n100 = nightHash31(i + vec3(1, 0, 0));
    float n010 = nightHash31(i + vec3(0, 1, 0));
    float n110 = nightHash31(i + vec3(1, 1, 0));
    float n001 = nightHash31(i + vec3(0, 0, 1));
    float n101 = nightHash31(i + vec3(1, 0, 1));
    float n011 = nightHash31(i + vec3(0, 1, 1));
    float n111 = nightHash31(i + vec3(1, 1, 1));
    return mix(mix(mix(n000, n100, f.x), mix(n010, n110, f.x), f.y),
               mix(mix(n001, n101, f.x), mix(n011, n111, f.x), f.y), f.z);
}
float nightFbm2(vec2 p) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += a * nightNoise2(p);
        p = p * 2.03 + vec2(17.3, 9.1);
        a *= 0.5;
    }
    return v;
}

// ── 银河：沿银道面的程序化带（银极/银心 J2000 赤道坐标固定）──
vec3 nightMilkyWay(vec3 eq) {
    vec3 d = normalize(eq);
    // 银极 RA 192.859° Dec 27.128°；银心 RA 266.405° Dec -28.936°。
    vec3 pole = vec3(-0.8676, -0.1981, 0.4560);
    vec3 gc = vec3(-0.0548, -0.8734, -0.4838);
    float b = dot(d, pole); // sin(银纬)
    float band = exp(-(b * b) / (0.16 * 0.16));
    if (band < 0.003) return vec3(0.0);
    float lon = atan(dot(d, cross(pole, gc)), dot(d, gc));
    float streak = nightFbm2(vec2(lon * 2.5, b * 8.0));
    float dark = smoothstep(0.35, 0.7, nightFbm2(vec2(lon * 1.3 + 5.0, b * 4.0)));
    float glow = band * (0.4 + 0.6 * streak) * (1.0 - 0.6 * dark * band);
    glow *= 0.7 + 0.5 * max(dot(d, gc), 0.0); // 银心方向更亮
    return vec3(0.9, 0.85, 0.75) * glow * 0.0012;
}

// ── 月亮：解析球体相位（日-月几何决定明暗界线）+ 程序化月面 + 地照 + 月晕 ──
vec3 nightMoon(vec3 dir, vec3 T) {
    vec3 md = normalize(night.aMoon.xyz);
    float cosRho = clamp(dot(dir, md), -1.0, 1.0);
    float rho = acos(cosRho);
    float R = max(night.aMoon2.z, 1e-4);
    if (rho > R * 6.0) return vec3(0.0);
    vec3 col = vec3(0.0);
    if (rho < R) {
        vec3 off = dir - md * cosRho;
        float offLen = length(off);
        vec3 offDir = offLen > 1e-6 ? off / offLen : normalize(cross(md, vec3(0, 1, 0.001)));
        // 可见面法线指向相机：中心处 = -md；边缘沿 offDir 倾斜。
        vec3 n = normalize(-md * cos(rho) + offDir * sin(rho));
        float lambert = max(dot(n, normalize(night.aSun.xyz)), 0.0);
        float maria = 0.72 + 0.28 * nightNoise3(n * 3.5 + vec3(7.7));
        float craters = 0.88 + 0.12 * nightNoise3(n * 42.0);
        float albedo = 0.12 * maria * craters; // 月面反照率 ~0.12（真实值）
        float lit = lambert * albedo * 8.0;    // 标定：满月盘 ≈ aMoon.w
        float earth = night.aMoon2.y * (1.0 - lambert) * 0.02; // 地照（新月抱旧月）
        col += vec3(1.0, 0.98, 0.92) * (lit + earth) * night.aMoon.w;
    }
    // 月晕（前向散射，弱于太阳 glow 一个量级）
    float glow = exp(-rho / (R * 2.0)) * 0.008 * night.aMoon.w * night.aMoon2.x;
    col += vec3(0.7, 0.8, 1.0) * glow;
    return col * T;
}

// ── 极光：高空球壳帘幕 raymarch（发射体，加色；OI 557.7/630.0nm + N2+ 427.8nm）──
vec3 nightAurora(vec3 dir) {
    float inten = night.aAurora.x;
    if (inten < 0.001 || dir.y < 0.02) return vec3(0.0);
    float Rg = night.aFlags.z;
    vec3 center = vec3(night.aCamera.x, -Rg, night.aCamera.z);
    vec3 ro = night.aCamera.xyz - center;
    float rIn = Rg + 90000.0;   // 绿主带底 ~90km
    float rOut = Rg + 300000.0; // 红顶 ~300km
    float b = dot(ro, dir);
    float roSq = dot(ro, ro);
    float discOut = b * b - (roSq - rOut * rOut);
    if (discOut < 0.0) return vec3(0.0);
    float tFar = -b + sqrt(discOut);
    float discIn = b * b - (roSq - rIn * rIn);
    float t0;
    if (roSq < rIn * rIn) {
        t0 = -b + sqrt(max(discIn, 0.0)); // 相机在壳内：从内球穿出点起
    } else {
        t0 = max(-b - sqrt(max(discIn, 0.0)), 0.0);
    }
    float t1 = min(tFar, t0 + 450000.0);
    if (t1 <= t0) return vec3(0.0);
    const int STEPS = 12;
    float dt = (t1 - t0) / float(STEPS);
    vec3 acc = vec3(0.0);
    float t = t0 + dt * 0.5;
    for (int i = 0; i < STEPS; ++i, t += dt) {
        vec3 p = ro + dir * t;
        float r = length(p);
        float h = (r - Rg) / 1000.0; // km
        vec3 n = p / r;
        float az = atan(n.x, n.z);
        // 帘幕褶皱：沿方位角的 ridged FBM，随时间漂移
        float u = az * night.aAurora.w + night.aAurora.y * night.aAurora.z;
        float fold = nightFbm2(vec2(u, h * 0.012));
        float curtain = smoothstep(0.42, 0.78, 1.0 - abs(fold * 2.0 - 1.0));
        // 垂直发射剖面：绿主带 115km + 红顶 170-260km + 紫下缘 95km
        float green = exp(-pow((h - 115.0) / 28.0, 2.0));
        float red = smoothstep(170.0, 260.0, h) * 0.45;
        float purple = exp(-pow((h - 95.0) / 12.0, 2.0)) * 0.5;
        vec3 emit = vec3(0.12, 1.0, 0.35) * green + vec3(0.85, 0.12, 0.10) * red +
                    vec3(0.35, 0.12, 0.85) * purple;
        acc += emit * curtain * dt * 2.5e-8 * inten;
    }
    return acc * smoothstep(0.02, 0.12, dir.y);
}

// ── 夜空层合成：星空 + 银河 + 月亮 + 极光 + 气辉底色，全部乘大气透射率 ──
vec3 nightSkyLayer(vec3 dir, sampler2D transLut) {
    if (night.aFlags.y < 0.5 || night.aNight.x < 0.001) return vec3(0.0);
    float vis = night.aNight.x * (1.0 - night.aFlags.x * 0.95);
    vis *= smoothstep(-0.02, 0.02, dir.y); // 地平线以下不画
    if (vis < 0.001) return vec3(0.0);
    // 世界方向 → 赤道系（星图烘焙系）
    vec3 eq = vec3(dot(night.aWorldToEq0.xyz, dir), dot(night.aWorldToEq1.xyz, dir),
                   dot(night.aWorldToEq2.xyz, dir));
    // 大气消光（透射率 LUT：u=mu*0.5+0.5, v=高度归一化）
    vec3 T = textureLod(transLut, vec2(dir.y * 0.5 + 0.5, night.aCamera.w), 0.0).rgb;
    vec3 col = vec3(0.00015, 0.0002, 0.00045) * vis; // 气辉底色（夜非纯黑）
    // 星空（per-cell 闪烁：低幅、低频，真实大气闪烁量级）
    float wash = 1.0 - clamp(night.aMoon2.w, 0.0, 1.0);
    float cellHash = nightHash31(floor(eq * 220.0));
    float twinkle = 0.88 + 0.12 * sin(night.aNight.w * 2.5 + cellHash * 6.2831);
    vec3 stars = textureLod(starMap, eq, 0.0).rgb;
    col += stars * night.aNight.y * vis * wash * twinkle * T;
    // 银河
    col += nightMilkyWay(eq) * night.aNight.z * vis * wash * T;
    // 月亮（薄云可透，浓云遮）
    col += nightMoon(dir, T) * (1.0 - night.aFlags.x * 0.85);
    // 极光（发射层，在云之上但阴天不可见）
    col += nightAurora(dir) * vis * T;
    return col;
}
