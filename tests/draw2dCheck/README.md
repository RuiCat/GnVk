# draw2dCheck — 2D 绘制面 golden 验收

> 2D_LIBRARY_PLAN Phase 0 产物：不驱动 UI 控件，直接调 GNg 2D 公共面画标准图案 →
> `GN_GrabFrame` 像素回读断言。**锁住现有 2D 绘制行为**：后续批处理/着色器/画布改动
> 必须先过这里（与 gpuCheck golden 化同口径）。lavapipe 离屏，`make draw2dCheck`，已并入 smoke/ci。

## 色彩口径

离屏目标是 sRGB 格式（format=50）：传入颜色按线性解释、写入时 sRGB 编码
（0xE0→241、0x30→120、0x80→188）。断言阈值按 sRGB 传递函数校准。

## 站点表（22）

| 站点 | 锁的行为 |
|---|---|
| d2d.quad.solid | 纯色 quad（null-img 走白纹理） |
| d2d.image.sample | 8×8 纹理放大采样 |
| d2d.grad.center | 四角渐变中心 = 对角线 (c0+c2)/2（两三角形插值口径） |
| d2d.grad.cornerTR / cornerBL | 渐变角点颜色归属（c0=TL c1=TR c2=BR c3=BL） |
| d2d.line.thick / thickOut | 粗线段覆盖与线外背景 |
| d2d.frame.edge / center | 矩形边框 lw 覆盖与框心留空 |
| d2d.rot.center / cornerOut | 45° 旋转菱形中心有色、原角点位置无色 |
| d2d.scissor.inside / outerOnly / outside | 嵌套剪裁求交（外∩内） |
| d2d.scissor.noLeak | 撤剪裁后绘制不被泄漏吞掉（DA-1130-13 同族） |
| d2d.blend.null / normal / bright / multiply / blackmask / dstAlphaMask | 6 种已实现混合的编码后像素值 |
| d2d.text.pixels | 字库文本路径出像素 |

## 已知约定

- 字体先行 warmup（历史兼容，与 uiCheck 同口径）：首笔 OutText 初始化字体图集/默认纹理。
- 混合模式 15 种只实现 6 种（其余 fallback NORMAL）——新实现一种必须来这里加 A/B 站点（库 P7）。
