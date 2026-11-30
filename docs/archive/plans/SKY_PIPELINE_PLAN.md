# 天空渲染管线 v2 —— 昼夜 · 天气 · 星空 · 月亮 · 极光

> **状态**：✅ 已交付（2026-11-29）— P0–P6 落地：天文时钟、BSC5 星图、解析月亮、极光帘幕、
> 统一环境快照与夜间 IBL 重烘；验证见 `tests/skyShowcase`（`make skyShowcaseVideo` 出 720p mp4）。
> 施工期两处偏离蓝图：① 环境烘焙改用简化 frag `gn3d_envbake.frag`（解析月盘+夜天光，不做星图/极光
> raymarch——128² IBL 不需要，且软渲染单采样变体对重 raymarch 不稳定）；② 夜可见线性值按 1/128 曝光口径标定。

> 性质：**新天空渲染管线规划**。目标：以现实天空为参考，做物理依据的昼夜循环与天气效果——
> 白天 / 黄昏 / 夜晚、雨 / 雪 / 雾、星空与银河、月亮（真实月相）、极光。
> 基线：当前工作区（`7572545` 之后），Linux-only、Vulkan、C++17、CMake/Make 双构建。
> 原则：**复用不重写**——L4 大气 LUT、云块、降水、雾 UBO、天气状态机全部保留；
> 本规划在其上补「天文时钟 + 夜空层 + 统一环境快照」，把散落在查看器里的接线收敛成一条管线。
> 前序文档：[SKY_WEATHER_PLAN.md](SKY_WEATHER_PLAN.md)（S1/S2a 天气地基）、
> [LIGHTING_PLAN.md](LIGHTING_PLAN.md) §4.6（L4 大气）、[L4_L3_CONTRACT.md](../../L4_L3_CONTRACT.md)（冻结契约）。

---

## 0. 口径与已定决策

1. **现实参考**：太阳/月亮位置用简化天文星历（渲染精度 ~0.5° 足够，不做天文导航级）；
   星空用真实亮星表（真实星座结构）；极光按真实发射线配色与高度分布；
   昼夜亮度关系用曝光曲线表达，**不靠抬高环境光把夜画亮**。
2. **无外部资产**：星空数据内嵌生成（公开域星表），月面/银河/极光全程序化；
   与仓库现有「程序化建模 + 固定 seed 确定性」路线一致（deskLamp/lightLab 同路数）。
3. **线性 HDR 域**：夜空层输出线性辐亮度，与 L4 LUT、云散射同一域；
   曝光/ACES/bloom 仍由 `gn3d_composite.frag` 统一施加（L4 契约 §0 不变）。
4. **单一数据源**：所有 pass 消费同一份 `sSKY_ENVIRONMENT` 快照；
   雾色/环境光/降水色调从当前天空辐亮度派生——把 SKY_WEATHER_PLAN 的「天雾同源」延伸到夜晚。
5. **验收产物**：CPU 单测 + gpuCheck 站点 + **lavapipe 离屏 mp4**（与 fire-lighting/light-lab 同路数）；
   真机视觉仍登记为桌面待验，不得写成已完成。
6. **回归守卫**：不接天文时钟时，`WeatherSystem::output()` 行为逐位不变
   （`SUN_DIRECTION` 常量保留为默认值）；既有 6 个天气预设参数不动，新字段默认 0。

---

## 1. 现状（源码证据）

| 能力 | 现状 | 证据 |
|---|---|---|
| 大气散射 | L4 已落地：透射率 LUT 静态上传 + sky-view LUT 脏标记 compute 重建；PBR/延迟空气透视（指数雾 fallback） | `atmosphereParams.h/.cpp`、`vkAtmosphereLut.cpp`、`gn3d_skyview.comp`、`sFOG_UBO.aAtmosphere2.w` |
| 天空基色 | sky-view LUT + 解析太阳圆盘/光晕 + 阴天压灰 + 地平线雾霭；地平线以下回落 horizonColor | `gn3d_skybox.frag`（101 行） |
| 太阳方向 | **常量，太阳永不移动** | `weather.cpp:20` `SUN_DIRECTION = {0.45,0.78,0.44}` |
| 时间系统 | 无（只有天气累计秒 `aTime`，用于云/降水动画） | `weather.h` `timeSeconds()` |
| 天气 | 6 预设（CLEAR/CLOUDY/RAIN/SNOW/FOG/STORM）平滑过渡 + 派生参数 | `weather.h/.cpp`（215 行） |
| 云 | 实例化包围盒云块 ≤128，盒内 raymarch，预乘 alpha | `vkCloudCube.cpp`、`gn3d_cloud_cube.vert/frag` |
| 降水 | CPU billboard 管线 + P9 GPU 粒子（64 B std430、262144 上限、CPU/GPU 对拍） | `vkPrecipitation.cpp`、`GN_3DparticleGPU.h`、`gn3d_particle.comp` |
| 雾 | 距离×高度指数雾 + 空气透视开关 | `vkAtmosphere.cpp`、`sFOG_UBO` |
| 后处理 | 曝光 + Reinhard/ACES + bloom + FXAA | `gn3d_composite.frag` |
| IBL | G3 重烘只在「天气目标变化 + 过渡结束」触发；**太阳移动不触发** | `mmdViewerWeather.cpp:325-345` |
| 环境光 | `ambientScale` 下限 **0.15**——夜晚和阴天一样亮 | `weather.cpp` `output()` 末尾 |
| 月亮/星空/极光 | **全无** | `grep -rniE 'moon\|aurora\|starfield' src assets/shaders` 无命中 |
| 光照 | 方向/点/聚光 + L3 阴影契约 + 多光源 cube shadow | `GN_3Dlight.h`、`L4_L3_CONTRACT.md` |

补充事实：

- sky-view LUT 只覆盖上半球、按「太阳方位相对角」参数化——太阳落到地平线下时 LUT 仍给出
  暮光色（单次散射积分本身支持负太阳角），**昼夜的大气基色不需要新模型**，缺的是节流与夜空叠加。
- `gn3d_skybox.frag` 的 S-27 注释已记录教训：不能用 `sunIntensity` 当阴天代理（夜间会被误判全阴天）。
  夜空可见度必须用**太阳高度角**独立驱动。
- 着色器共享函数走 `#include "*.glsl"` + `glslangValidator -I`（S-25 已建立），夜空函数可同法抽出。
- 云块 UBO 已含 `aSun`/`aAmbient`/`aFog`——夜间云只要喂月光/夜空环境色即可，不改云管线。

## 2. 差距清单

| 目标 | 缺什么 |
|---|---|
| 昼夜循环 | 天文时钟（时间→太阳/月亮方向）；LUT 重建节流；曝光 EV 曲线；夜间环境光策略 |
| 星空/银河 | 星表数据、星点烘焙、恒星时旋转、大气消光、闪烁、银河带 |
| 月亮 | 月相解析、程序化月面、地照、月晕、月光方向光 |
| 极光 | 帘幕模型、发射线配色、夜/纬度/云量可见度、天气接入 |
| 夜间天气 | 雾色/降水色调目前全是白天常量派生；夜间雾亮灰、雨滴过亮 |
| 一致性 | 太阳移动不重烘 IBL → 反射与天空脱节；环境光下限 0.15 抹平昼夜 |

## 3. 总体架构

```text
        cSKY_CLOCK（天文时钟，纯 CPU，可单测）
        世界时间 + 纬度/经度 + 倍速
          → sunDir / moonDir / moonPhase / 恒星时角
                    │
        WeatherSystem（现有，扩展 aurora 标量与时钟入口）
          预设 → 平滑过渡 → 云/雾/雨/雪/风/极光
                    │
                    ▼
        sSKY_ENVIRONMENT（每帧唯一环境快照，纯 CPU 派生，可单测）
          太阳/月亮/nightFactor/曝光EV/环境光/雾色/降水色调
                    │
   ┌────────────────┼──────────────────────────────┐
   ▼                ▼                              ▼
 GN_VkSetSky   GN_VkSetFog / 光照 UBO        GN_VkSetNightSky（新）
   │                │                              │
   ▼                ▼                              ▼
┌──────────────────── 3D pass ────────────────────────────┐
│ 1 天空：sky-view LUT 基色                                │
│        + 夜空层（星空/银河/月亮/极光）× 大气透射率        │
│        + 太阳圆盘（现有）                                │
│ 2 云块（现有；aSun/aAmbient 喂日/月混合光照）            │
│ 3 不透明（空气透视，现有）                               │
│ 4 降水（现有；色调乘环境快照）                           │
└──────────────────────────────────────────────────────────┘
                    ▼
   HDR composite：exposure = 2^EV(太阳高度) + ACES + bloom
```

天空合成公式（线性域，`gn3d_skybox.frag` + `skyNight.glsl`）：

```text
sky(dir) = atmosphereLUT(dir)                      // 昼/暮光基色，L4 现有
         + nightBase(dir)                          // 夜天光底色（气辉，非纯黑）
         + stars(dir, sidereal) × T(dir) × nightVis
         + milkyWay(dir) × T(dir) × nightVis
         + moon(dir) × T(dir)                      // 月亮自身也受大气消光
         + aurora(dir, time) × T(dir) × nightVis
         + sunDisc(dir)                            // 现有解析太阳
nightVis = smoothstep(-18°, -6°, sunAltitude) 的反向  // 天文昏影终→民用昏影
T(dir)   = 透射率 LUT 查表                            // 近地平线星星更暗更红（真实消光）
```

渲染顺序不变（天空最远、深度不写）；夜空层全部在天空 shader 内合成，**不新增几何 pass**
（极光用球壳帘幕 raymarch，也在天空 shader 内，见 §8）。

## 4. P0：天文时钟（纯 CPU）

新文件 `src/graphics/skyClock.h/.cpp`：

```cpp
namespace GN3d {
struct sSKY_CLOCK_INPUT {
    double julianDay;      // 连续儒略日（或提供 y/m/d/h/m/s 换算函数）
    float latitudeDeg;     // 地理纬度（默认 45°N）
    float longitudeDeg;    // 地理经度（默认 0°）
};
struct sCELESTIAL_STATE {
    GNg::sVEC3 sunDir;       // 指向太阳，世界 y-up
    GNg::sVEC3 moonDir;      // 指向月亮
    float sunAltitude;       // 太阳高度角（弧度）
    float moonAltitude;
    float moonPhase;         // 0=新月 0.5=满月 1=新月（照亮比例 = (1-cos 距角)/2）
    float siderealAngle;     // 本地恒星时角（星空旋转用）
};
sCELESTIAL_STATE computeCelestialState(const sSKY_CLOCK_INPUT& in);
}
```

- 太阳：低精度星历（Meeus《Astronomical Algorithms》低精度章）——
  太阳黄经 → 赤经/赤纬 → 时角 → 地平坐标；精度 ~0.5°，渲染足够。
- 月亮：简化轨道（黄白交角 5.14°、恒星月 27.32 d、近地点进动忽略）；
  月相由日-月黄经差（距角）解析得出，**不是贴图旋转**。
- 恒星时：GMST 简化公式 + 经度修正；星空按此角绕天极旋转（北半球绕 +y 附近天极）。
- 坐标约定遵守 [AXIS_CONVENTIONS.md](../../AXIS_CONVENTIONS.md)：世界 y-up，
  天球方向 = 地平坐标 → 世界方向的固定变换（北 = +z 或按现有约定，实现时钉死并写注释）。
- `WeatherSystem` 扩展：`setCelestial(const sCELESTIAL_STATE&)` 或 output 接受时钟快照；
  **未设置时沿用 `SUN_DIRECTION` 常量，行为逐位不变**。
- 单测（`testSkyClock.cpp`）：春分/夏至/冬至正午太阳高度、极昼/极夜边界（纬度 70°N）、
  月相周期 ≈29.53 d（朔望月）、恒星日 ≈23h56m、同输入确定性、非法输入钳制。

## 5. P1：昼夜大气与光照联动

1. **LUT 重建节流**（改 `vkAtmosphereLut.cpp`）：太阳方向变化 > **0.25°** 或大气参数脏才重建
   sky-view LUT；黄昏段（|太阳高度| < 10°）色变化快，阈值收紧到 0.1°。
   现状 dirty 机制为「太阳很少动」设计，昼夜循环下必须节流，阈值桌面/lavapipe 实测可调。
2. **太阳方向光**：颜色 = 透射率 LUT 在太阳方向查表（日落自然变红，复用 `evalTransmittanceLut`），
   强度 = `sunIntensity × T`；太阳低于地平线 → 强度 0。
3. **月光方向光**：冷色 `(0.62, 0.72, 1.0)`，强度 ∝ 月相照亮比 × 月亮高度衰减 × 天气衰减；
   上限取太阳的 ~1/20（真实满月照度约为太阳 1/400000，渲染域必须艺术压缩才可见——
   压缩比写进常量注释，桌面可调）。月光阴影复用 L3 方向阴影，**首版可选、默认关**。
4. **环境光曲线**：去掉 `ambientScale` 的 0.15 硬下限，改为太阳高度驱动：
   白天 1.0 → 民用昏影 ~0.3 → 天文夜 ~0.02（晴夜）；月夜按相位抬高；阴夜更低。
   下限只保留 0.005 防纯黑。
5. **曝光 EV 曲线**（`sSKY_ENVIRONMENT.exposureEV`）：白天 EV 0 基准，
   天文夜 +6..+8 EV 补偿，平滑过渡；`composite.exposure = 2^EV`。
   这是「夜晚可见但仍是夜」的关键——画面亮度靠曝光，场景光照关系靠物理。
6. **IBL 重烘策略**（扩 G3 触发）：太阳高度变化 > 2° 或昼/夜状态翻转也触发重烘，
   节流至多 N 秒一次（实时默认 5 s）；离线 timelapse 可逐帧烘。
   「关键帧烘焙 + 插值」（黎明/正午/黄昏/夜 4 组 SH）登记为 v2 可选，不进首版。

## 6. P2：星空与银河

- **数据**：Yale Bright Star Catalog（BSC5，公开域）取视星等 ≤ 5.0 的 ~1500 颗，
  字段 RA/Dec/星等/B-V；`tools/genStarCatalog.py` 一次性生成 `starCatalogData.inc` 入仓
  （确定性、来源与许可写进文件头；生成脚本可复跑核对）。
- **烘焙**：启动时 CPU 把星点 splat 到 **512×512×6 cubemap**（RGBA16F 或 RGBA8+亮度编码，
  实现时按带宽定；星等 → 亮度指数映射，点半径 ≥1.5 px 防走样），
  新文件 `vkNightSky.cpp` 持有纹理与 UBO。
- **采样**：天空 shader 用「恒星时旋转后的方向」采样星图——星空整体绕天极转，
  星座形状不变（真实周日运动）。
- **闪烁**：per-star hash × 低频时间噪声 × 低高度角增强（真实大气闪烁在低空更强）；
  幅度小（±10% 量级），不做成迪斯科。
- **银河**：沿银道面的程序化带（银道坐标变换固定矩阵），FBM 亮度 + 暗尘埃带；
  总亮度压在亮星之下，不抢戏。
- **夜天光底色**：`nightBase ≈ vec3(0.0002..0.001)` 蓝灰（气辉/黄道光量级），夜不是纯黑。
- **可见度**：`nightVis × (1 - overcast) × (1 - 月光washout) × T(dir)`；
  月光 washout ∝ 月相 × 月亮高度（满月附近暗星被淹没，真实效应）。
- 不采用 per-pixel hash  procedural 星：无真实星座结构，不符「现实参考」口径。
- gpuCheck：星图烘焙后非零像素数在预期量级；nightVis=0 时夜空层贡献为 0；
  同 seed 烘焙逐位一致。

## 7. P3：月亮

- **月盘**：角半径 ~0.26°（与太阳同量级），解析圆盘 + 相位明暗界线：
  照亮比由日-月-地几何（距角）决定，明暗界线是球面大圆投影——**真实月相**。
- **月面**：程序化（低频 maria 暗斑 + 高频坑噪声，固定 seed 1337 同云噪声路线），
  无外部贴图；月面反照率 ~0.12 量级（真实月面很暗，靠曝光显亮）。
- **地照**：暗面微弱地球反照，强度 ∝ (1 - 照亮比)（新月附近「新月抱旧月」）。
- **月晕**：前向散射 glow，复用太阳 glow 公式、强度弱一个量级。
- **消光**：月亮整体乘 `T(dir)`——低空月亮偏红偏暗（真实）。
- 月光方向光与 P1 联动；月亮位置由 P0 时钟给出，与月相自洽。
- gpuCheck：满月/新月/上弦的照亮像素比例单调；月盘中心方向与 `moonDir` 一致。

## 8. P4：极光

- **物理参考**：极光发射高度 90–150 km（绿 557.7 nm OI 主带）、200 km+ 红 630.0 nm、
  下缘 N₂⁺ 蓝紫 427.8 nm；帘幕沿磁力线垂直延展、水平方向褶皱漂移。
- **渲染**：天空 shader 内对「高空球壳带」做帘幕 raymarch（复用 L4 球面求交工具）：
  - 水平：1D 帘幕坐标 × FBM 褶皱 × 时间漂移（太阳风强度驱动速度与亮度）；
  - 垂直：发射剖面——绿主带 exp 衰减 + 红顶 + 紫下缘，按高度混合三条发射线颜色；
  - 步数 ≤ 16（薄发射层、无自阴影），代价远低于体积云；
  - **加色混合**（发射体）；提前返回必须写 `vec4(0)`——预乘 alpha 历史教训
    （2026-11-01 天空全黑根因，见 L5_CLOUD_CONTRACT §2）。
- **可见度**：`nightVis × auroraIntensity × (1 - overcast)`；
  极光在云之上，但阴天看不见——用云量因子衰减而不是几何遮挡。
- **天气接入**：`WeatherState` 新增 `aurora` 标量（0..1，默认 0，既有 6 预设行为不变）；
  新预设 `AURORA_NIGHT`（晴夜 + aurora 0.8，可选小雪）。极光活跃时给环境光弱绿增量（默认关）。
- **纬度口径**：极光可见度默认按「场景就在高纬」处理（不做全球磁场模型）；
  纬度因子留参数，首版恒 1。
- gpuCheck：aurora=0/1 同帧差异 > 阈值且值有限；白天（nightVis=0）贡献为 0。

## 9. P5：天气现实感与夜间耦合

| 项 | 内容 |
|---|---|
| 雾色同源 | `out.fog.color` 改为从**当前天空地平线辐亮度**派生（含夜/暮光），替换白天常量 `FOG_GRAY` 插值；夜雾被月光/极光染亮 |
| 降水色调 | `precipitation.frag` 乘环境快照环境色（现在是白天常量）；夜雨滴暗、雪片月光冷白 |
| 雨 | 评估从 CPU billboard 迁 P9 GPU 粒子（雨丝沿速度拉长已有，迁移后数量上限 7000→2 万+）；迁移与否以 lavapipe 实测帧时间定，不预设结论 |
| 雪 | 雪花 sprite 旋转 + 正弦漂移（现有风场叠加）；尺寸/速度参数维持 SKY_WEATHER_PLAN §6 表 |
| 云块夜间 | `aSun` 喂「太阳+月光」混合方向光、`aAmbient` 喂夜空环境色——云管线不改，只改喂数 |
| 闪电（可选） | STORM 随机闪光方向光 + 天空瞬时亮度；默认关，不进首版验收 |
| 湿面反射 | 登记 v2，不进本规划首版 |

**验收矩阵**：6 预设 × {正午, 黄昏, 夜} + AURORA_NIGHT × {夜}，每格截图/帧序列，
雾/降水/云/天空颜色同源检查（目视 + 像素采样断言）。

## 10. 文件与接口规划（单功能 <500 有效行）

| 文件 | 职责 | 预估有效行 |
|---|---|---|
| `src/graphics/skyClock.h/.cpp`（新） | 天文时钟：太阳/月亮/恒星时（纯 CPU） | ~260 |
| `src/graphics/starCatalog.h/.cpp` + `starCatalogData.inc`（新） | 星表数据 + 星等/颜色换算 + cubemap 烘焙（纯 CPU） | ~200 + 数据 |
| `tools/genStarCatalog.py`（新） | BSC5 → inc 一次性生成（来源/许可注释） | ~120 |
| `src/graphics/skyEnvironment.h/.cpp`（新） | `sSKY_ENVIRONMENT` 派生：nightVis/EV/环境光/雾色/降水色调（纯 CPU） | ~220 |
| `src/graphics/weather.h/.cpp`（改） | aurora 标量、时钟入口、夜间 ambient 曲线 | +~80 |
| `src/graphics/_Vulkan/vkNightSky.cpp`（新） | 星图 cubemap 上传、NightSky UBO、描述符 | ~200 |
| `src/graphics/_Vulkan/vkAtmosphereLut.cpp`（改） | 太阳移动节流重建 | +~40 |
| `assets/shaders/skyNight.glsl`（新） | 星空/银河/月亮/极光共享函数 | ~280 |
| `assets/shaders/gn3d_skybox.frag`（改） | 夜空层合成 + nightVis/T 消光 | +~60（仍 <200） |
| `assets/shaders/precipitation.frag`（改） | 环境色调 | +~10 |
| `src/graphics/_Vulkan/GN_Vk.h`（改） | `sNIGHT_SKY_UBO` / 新 API 声明 | +~40 |
| `tests/mmdViewer/mmdViewerWeather.cpp`（改） | 时钟接线、EV、IBL 触发扩展 | +~80 |
| `tests/skyShowcase/`（新） | mp4 验收 demo（见 §11 P6） | ~300 |
| `tests/unit/testSkyClock.cpp` / `testStarCatalog.cpp` / `testSkyEnvironment.cpp`（新） | 纯 CPU 单测 | ~400 合计 |

- **UBO 决策**：夜空参数走**独立 `sNIGHT_SKY_UBO`**（沿用 SKY_WEATHER_PLAN 决策 2 的教训：
  不扩 SceneUBO/SkyboxUBO 到难以维护）；绑定槽在 L4_L3_CONTRACT 槽表之后插入并**登记进契约**。
- 命名：新文件 camelCase、类型 PascalCase、`GN_*` 外部契约名保留；注释遵守 COMMENT_STYLE。
- 星空/月亮/极光函数全部进 `skyNight.glsl`，天空 shader 只做合成——避免 skybox.frag 膨胀。

## 11. 分阶段落地与验收

| 阶段 | 内容 | 验收（沙箱可做） |
|---|---|---|
| P0 | 天文时钟 + WeatherSystem 时钟入口 | `make unit` 新增用例全绿；不接时钟行为逐位回归 |
| P1 | LUT 节流 / EV 曲线 / 夜间 ambient / 太阳光透射率色 / 月光 / IBL 触发 | gpuCheck `sky.cycle`（太阳高度序列下天空像素单调变暗）；**24h 昼夜 timelapse mp4** |
| P2 | 星表 + 星图烘焙 + 星空/银河 shader | gpuCheck `sky.stars`；**晴夜星空 mp4**（含恒星时旋转） |
| P3 | 月相/月面/地照/月晕 | gpuCheck `sky.moon`（相位照亮比单调）；**月相序列 mp4** |
| P4 | 极光帘幕 + AURORA_NIGHT 预设 | gpuCheck `sky.aurora`；**极光夜 mp4**（可与雪叠加） |
| P5 | 雾色/降水/云块夜间耦合 + 雨雪升级 | 6 预设 × 昼夜矩阵帧序列；**天气昼夜 montage mp4** |
| P6 | `tests/skyShowcase` 集成 + 文档回写 | 720p mp4 下载交付；`make ci` 全绿；REMAINING_GAPS/CHANGELOG 回写 |

- 每阶段通用门禁：`make unit` 0 failed、`make shaders` 全过、lint 0 违规、
  gpuCheck 新站点（lavapipe）、符号/ABI 按内部变更登记。
- mp4 走既有离屏渲染 + 帧序列合成路线（physicsVideo/fire-lighting 同路数）；
  lavapipe 下逐帧预渲染，不要求实时帧率；**性能基线如实记录，不得写成已达实时目标**。
- 真机视觉（闪烁幅度/极光观感/月面细节/曝光曲线）登记桌面待验。

## 12. 风险与待决

1. **LUT 重建成本**：192×108×32 步 compute 在 lavapipe 上逐帧重建可能偏慢——节流阈值实测调；
   离线 timelapse 不受影响。
2. **星图走样**：512×6 cubemap 下暗星点可能 <1 px——splat 半径下限 + 星等截断（≤5.0）控制；
   必要时升 1024（带宽 ×4，实测决定）。
3. **夜视策略方向**：必须走曝光 EV，不抬 ambient——S-27 教训（sunIntensity 当代理）的同类错误
   会把夜画成灰天。
4. **预乘 alpha**：夜空层/极光所有提前返回写 `vec4(0)`；天空 shader 是不透明输出（alpha=1），
   极光在天空内合成是加色，不走云块的预乘管线——两条路径不要混。
5. **IBL 重烘频率**：实时 5 s 节流下快速 timelapse 反射会滞后——离线逐帧烘解决；
   关键帧插值留 v2。
6. **星表许可**：BSC5 公开域，来源 URL + 生成脚本入仓可复核；不引入其它星表。
7. **月亮/星空与云块遮挡**：云块深度测试开、天空深度不写——云自然遮住星空/月亮/极光（正确）；
   极光在云之上但阴天不可见，用可见度因子处理（§8），不做几何遮挡。
8. **回归面**：weather.cpp 改 output() 派生逻辑影响既有 6 预设——单测逐位回归守卫先写再改。

## 13. 参考

- Hillaire 2020, *A Scalable and Production Ready Sky and Atmosphere Rendering Technique*
  （库内 [papers](../../papers/README.md) #5）——L4 基座，本规划不改其模型。
- Bruneton 2017, *A Qualitative and Quantitative Evaluation of 8 Clear Sky Models*（库内 #6）
  ——晴空模型选型依据（不选 Preetham：低太阳角偏差大，昼夜循环恰好全程低太阳角）。
- Meeus, *Astronomical Algorithms*（低精度章）——太阳/月亮/恒星时简化公式。
- Yale Bright Star Catalog 5（公开域，http://tdc-www.harvard.edu/catalogs/bsc5.html）——星表数据。
- 极光发射线：OI 557.7 / 630.0 nm、N₂⁺ 427.8 nm（标准大气物理）；高度分布 90–150 km 绿主带。
- 月面反照率 ~0.12、满月照度 ~0.1–0.3 lux（渲染压缩比在常量注释中写明出处与取舍）。

## 14. 复算锚点

```bash
sed -n '15,25p' src/graphics/weather.cpp                 # SUN_DIRECTION 常量
sed -n '/WeatherOutput WeatherSystem::output/,/^}/p' src/graphics/weather.cpp
cat assets/shaders/gn3d_skybox.frag                      # 天空合成现状
grep -n 'recordAtmosphereLutUpdate\|dirty' src/graphics/_Vulkan/vkAtmosphereLut.cpp
sed -n '320,350p' tests/mmdViewer/mmdViewerWeather.cpp   # G3 重烘触发
head -40 src/graphics/_Vulkan/vkCloudCube.cpp            # 云块契约
grep -n 'exposure\|tonemapMode' assets/shaders/gn3d_composite.frag
```
