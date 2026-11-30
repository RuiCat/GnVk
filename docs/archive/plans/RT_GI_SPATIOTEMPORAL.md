# 引擎区域时间平均光追 GI（时空复用）实现记录

> **状态**：📋 已完成 — 2026-11-29 落地。空域 à-trous + 时域累积两半各自引擎化，组装成消费任意网格 TLAS 的通用 RT-GI 链路，lavapipe 端到端验证通过。取代 [ENGINE_RT_GI_PLAN.md](../history/ENGINE_RT_GI_PLAN.md) 的屏幕空间升级设想（实际架构有出入，见 §6）。

本文记录"使用区域时间平均算法的光线追踪"从可行性分析到引擎落地的完整结果。
所有数字来自 lavapipe 软件渲染实测（`GN_HEADLESS=1` + `VK_ICD_FILENAMES=…/lvp_icd.json`）。

---

## 1. 总体架构

区域时间平均 = **时域累积**（跨帧复用历史样本）+ **空域滤波**（单帧内边缘保持去噪）。
引擎把两半做成独立可复用模块，再组装成完整链路：

```
GN_VkRayQuerySceneTlas()          引擎 TLAS（vkRayQuery.cpp，任意网格 AddMesh）
        │
        ▼
gn_rt_trace.comp                  ray query 路径追踪（2 弹射 + 太阳阴影 + 天空 fill）
        │  curColor(vec4) / curWorld(vec4 xyz+valid)
        ▼
GN_VkRtTemporal（vkRtTemporal）   时域：相机/物体运动重投影 + 深度校验 + 邻域钳制 + running-mean/EMA
        │  resolved color(vec4 rgb+count) + depth(float)
        ▼
GN_VkRtDenoise（vkRtDenoise）     空域：à-trous cross-bilateral（方差自适应 + 深度/亮度边缘停止）
        │
        ▼
   RGBA8 输出（uint[]，小端 R,G,B,A）
```

两半的缓冲接口对齐（`vec4(rgb+count)` + `float depth`），可直接串接，也可单独消费。

## 2. 模块清单

| 模块 | 文件 | 着色器 | 职责 |
|---|---|---|---|
| 空域滤波 | `src/graphics/_Vulkan/vkRtDenoise.cpp/.h` | `gn_rt_denoise.comp` | à-trous 3×3 B3-spline，5 迭代步长 1/2/4/8/16，局部 3×3 方差自适应核宽，末迭代 tonemap+编码 |
| 时域累积 | `src/graphics/_Vulkan/vkRtTemporal.cpp/.h` | `gn_rt_temporal.comp` | 重投影（含 dynSphere 物体运动）+ 深度校验 + 3×3 历史邻域钳制 + running-mean（静止）/EMA 0.15（运动） |
| 链路组装 | `src/graphics/_Vulkan/vkRtGi.cpp/.h` | `gn_rt_trace.comp` | trace→时域→空域编排，history ping-pong + 上一帧相机维护 |
| 时域 SSGI | `src/graphics/_Vulkan/vkSsgi.cpp` | `gn3d_ssgi_temporal.frag` | 延迟 GI 路径的屏幕空间时域累积（独立于 RT 链路） |

每个模块均为**设备参数化核心**（`rtDenoiseCreate/…`、`rtTemporalCreate/…`，不依赖 GN_Vk 全局）
+ **引擎级 API**（`GN_VkRtDenoise*`、`GN_VkRtTemporal*`、`GN_VkRtGi*`，绑定 GN_Vk 设备）。
设备参数化使 Cornell 预览（独立设备）与引擎（GN_Vk 设备）共用同一实现。

## 3. 关键工程决策

### 3.1 安全 copy 架构（时域 SSGI，避 VUID-03047）

引擎反复警告：不能更新当前命令缓冲已绑定的描述符集。时域 SSGI 用 ping-pong history：
denoise 写 `history[cur]`，`vkCmdCopyImage` 到**固定** `ssgiDenoised`（延迟 binding 13 永不改），
两个预写描述符集按帧绑定——全程零每帧描述符更新。

### 3.2 录制前 SetInputs（RT 链路）

`rtDenoiseSetInputs` / `rtTemporalSetInputs` 在 `vkBeginCommandBuffer` **之前**主机侧更新描述符，
录制时只绑定+dispatch，避开 VUID-03047。

### 3.3 上下文 NSDMI

`vkContext.inc` 新增 SSGI 时域字段用 C++17 默认成员初始化（NSDMI），不碰巨型构造函数初始化列表，
避免未初始化句柄崩溃。

### 3.4 默认关闭 / 优雅降级

- 时域 SSGI：`GN_VkSetSsgiTemporal(true)` 开启，默认走原单帧 denoise 路径（逐位不变）。
- RT 链路：`GN_VkRtGiCreate` 在 `!rayQuerySupported` 或场景未就绪时返回 false。
- Cornell 滤波：`gpuRtEnableFilter` 默认关，保留 CPU parity（MAE=0）。

## 4. 验收（lavapipe 实测）

| 站点 | 指标 | 结果 |
|---|---|---|
| Cornell 空域滤波（委托引擎 rtDenoise） | 噪声抑制 | off 5.51 → on 0.06，**85.87×**，均值漂移 3.33（≈1.8%） |
| Cornell 物体运动重投影 | 运动球噪声 | camOnly 2.60 → obj 1.95，**1.34×** |
| Cornell 默认 parity | MAE vs CPU | **0.000**（滤波关闭逐位一致） |
| `gpuCheck rt.temporal` | 合成缓冲 running-mean 降噪 | curVar 0.01999 → outVar 0.00007，**289×**（=17²，理论值） |
| `gpuCheck 3d.ssgi.temporal` | 时域 SSGI 端到端 | 输出 RGBA=1.000,0.275,0.503（有效） |
| `gpuCheck rt.gi` | 全链路 trace→时域→空域回读 | **nonBlack=4096/4096** |
| gpuCheck 总计 | — | **129/0/0** |
| 门禁 | spv-check / lint / warnings | 一致 / 0 / 142<500 |

## 5. 重要修正：lavapipe 支持 ray-query

早期判断"通用 ray-query 被 lavapipe 阻塞"**不准确**。崩溃的只是 Cornell **独立设备**创建
（`tests/cornellBox/cornellRtDevice.cpp` 的特性 pNext 链触发 lavapipe stack-smashing，基线同样崩溃）；
**引擎设备**的 ray-query 完全可用（`GN_VkRayQuerySupported()` 实测 true）。因此通用 RT-GI 全链路
在软件渲染下即可端到端验证（`rt.gi` 4096/4096），无需真机。

## 6. 与 ENGINE_RT_GI_PLAN 的架构差异

原计划（[ENGINE_RT_GI_PLAN.md](../history/ENGINE_RT_GI_PLAN.md)，已转历史）设想把 SSGI **fragment shader**
升级为 ray query（binding 6 = TLAS，屏幕空间起点）。实际落地走了**独立 compute 链路**：

| 维度 | 原计划 | 实际 |
|---|---|---|
| trace 阶段 | SSGI fragment 内 ray query | 独立 `gn_rt_trace.comp` compute |
| 去噪 | 复用 SSGI 双边 | 独立时空两模块（rtTemporal + rtDenoise） |
| 时域 | 未规划 | running-mean/EMA + 物体运动重投影 + 邻域钳制 |
| 输出 | 半分辨率 SSGI 接延迟合成 | RGBA8 独立输出（可接 GI/显示） |

屏幕空间 SSGI 路径保留并 independently 加了时域（`gn3d_ssgi_temporal.frag`），与 RT 链路并存。

## 7. 复现命令

```bash
# 门禁（lavapipe）
export VK_ICD_FILENAMES=/path/to/lvp_icd.json GN_HEADLESS=1
make gpuCheck          # 含 rt.temporal / rt.gi / 3d.ssgi.temporal
make cornellGpuRtProbe # 空域 85.87× / 物体运动 1.34× / parity MAE=0

# 时域 SSGI 视觉验收（Cornell 延迟场景）
GN_HEADLESS_FRAMES=60 CORNELL_VIDEO=1 CORNELL_VIDEO_DIR=video-frames \
  CORNELL_SSGI_TEMPORAL=1 ./build-cmake/cornellBox
```

## 8. 已知边界 / 未做项

- RT 链路 trace 为 v1：2 弹射、程序化材质调色板（无材质贴图采样）、单方向光；多光源/纹理 albedo 待接。
- 物体运动重投影目前以 `dynSphere`（单球）参数化演示；通用逐物体 motion vector 待扩展。
- RT 链路输出尚未接进延迟 GI 合成槽（独立 RGBA8 输出）；与 SSGI 的 GI 贡献合流待设计。
- 真机 GPU 视觉复验未做（lavapipe 已验证功能正确性）。
