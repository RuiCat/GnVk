# draw2dCheck — 2D 绘制面 golden 验收

> 2D_LIBRARY_PLAN Phase 0 产物：不驱动 UI 控件，直接调 GNg 2D 公共面画标准图案 →
> `GN_GrabFrame` 像素回读断言。**锁住现有 2D 绘制行为**：后续批处理/着色器/画布改动
> 必须先过这里（与 gpuCheck golden 化同口径）。lavapipe 离屏，`make draw2dCheck`，已并入 smoke/ci。

## 色彩口径

离屏目标是 sRGB 格式（format=50）：传入颜色按线性解释、写入时 sRGB 编码
（0xE0→241、0x30→120、0x80→188）。断言阈值按 sRGB 传递函数校准。

## 站点表（98 = 22 golden + 21 图元 + 12 变换 + 11 渐变填充 + 3 动画 + 10 剪裁 + 8 图层 + 3 混合文本 + 2 DitherBlur + 6 可分离混合）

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
| d2d.point.on / off | 点图元中心有色、点外背景 |
| d2d.circle.center / edge / out | 圆扇形细分：圆心/r-2 有色、r+3 背景 |
| d2d.arc.on / hollow | 弧带中点有色、弧心空（非饼） |
| d2d.ring.on / hollow / out | 环带中径有色、环心空、环外背景 |
| d2d.poly.convex / convexOut | 凸多边形内外 |
| d2d.poly.concave / notch | 凹 L 形耳切：左腿内部有色、缺口背景 |
| d2d.bezier.on / off | 三次贝塞尔 t=0.5 点（(p0+3p1+3p2+p3)/8）有色、曲线下背景 |
| d2d.roundrect.center / cornerCut / edge | 圆角矩形中心/顶边有色、尖角位置被切 |
| d2d.bezierQuad.on / off | 二次贝塞尔 t=0.5 点有色、曲线下背景 |
| d2d.xf.translateOn / off | T(60,0) 传值平移后位置有色、原位置背景 |
| d2d.xf.identityParity | 旧 API 与 xf=单位阵重载同色（nullptr 路径逐位一致） |
| d2d.xf.rotateCenter / cornerOut | 绕心 45°（T(-c)·R·T(c) 复合）中心有色、原角点背景 |
| d2d.xf.scaleOn / off | S(2,1) 加宽区有色、原区背景 |
| d2d.xf.composeST / composeTS | 先缩放后平移 vs 先平移后缩放落点不同（顺序不可交换） |
| d2d.xf.ellipseX / ellipseY | 绕心非均匀缩放圆→椭圆：x 半径 40、y 半径仍 20 |
| d2d.xf.bezier | 贝塞尔控制点随矩阵变换（仿射不变性）t=0.5 点位移 |
| d2d.radial.center / edge / mid | 径向渐变中心=内色、外缘≈外色、中径≈解析插值（环带近似） |
| d2d.radial.innerDisk | innerR 内纯色盘 |
| d2d.linear.hLeft / hMid / hRight | 水平三色标渐变：左红/色标 0.5 绿/右蓝 |
| d2d.linear.vTop / vBottom | 垂直白→黑渐变（底阈值计 sRGB 抬升） |
| d2d.tile.cells / period | REPEAT 平铺棋盘格交替 + 16px 周期接缝一致 |
| d2d.pathAnim.pos / notThere | 路径动画 3 帧×16ms → t=0.48 位置有色、终点尚无标记 |
| d2d.sm2d.stateColor | 状态机参数转换 idle→run 后绘制决策切红 |
| d2d.clip.circleIn / circleOut | 圆剪裁内有色、外角背景（掩码趟不污染颜色） |
| d2d.clip.popRestore | pop 后无剪裁泄漏 |
| d2d.clip.roundIn / roundCorner | 圆角矩形内有色、尖角位置被裁 |
| d2d.clip.polyIn / polyOut | 三角形剪裁内外 |
| d2d.clip.nestIn / nestOutA | 两圆位平面嵌套求交：交集有色、A-only 被 B 层裁掉 |
| d2d.clip.popOuter | pop 恢复外层后 A-only 区有色 |
| d2d.rt.loadPreserve / clearNew | isnew=false LOAD 保留旧内容 / true CLEAR 透明 |
| d2d.rt.msaaEdge / msaaHard | 4x MSAA 边缘半覆盖 vs 1x 硬边（0 或满） |
| d2d.layer.mix / order | 两层不同不透明度混合 / 层序交换后不透明层在上 |
| d2d.layer.invisible / noPollute | 隐藏层不参与合成 / 离屏层内容不泄漏主帧 |
| d2d.blend.screen / darken | screen=1-(1-s)(1-d) / darken=min(s,d)（固定功能标准混合，解析值比对） |
| d2d.textDraw | TextDraw 默认字体回退出像素 |
| d2d.ditherBlur.blur / dither | 源纹理高斯模糊边缘中间值 / Bayer 抖动方差 |
| d2d.sep.soft/hard/dodge/screen/burn/excl | 6 种可分离混合反馈环，命中 W3C 解析值 |

## 整帧哈希口径（选项3：排除文本区，跨环境健壮）

`d2d.golden.hash` 对帧2 做整帧 sha256，但**哈希前掩码三处文本区**（warmup 480,20 /
"2D golden" 20,280 / "TXT" 160,1220，各含 padding）——字形渲染随 FreeType/驱动版本变化
（环境敏感），文本行为由语义站点 `d2d.text.pixels`/`d2d.textDraw` 守卫，整帧哈希只锁
确定性几何像素。基线 `golden_frame.sha256` 为掩码后哈希；换环境若几何渲染一致则 diff=0。

## 已知约定

- 字体先行 warmup（历史兼容，与 uiCheck 同口径）：首笔 OutText 初始化字体图集/默认纹理。
- 混合模式 15 种只实现 6 种（其余 fallback NORMAL）——新实现一种必须来这里加 A/B 站点（库 P7）。
- 图元画布 640×1400（P7 扩展）；可分离混合走反馈环（GENERAL+input attachment+自依赖，图需 INPUT_ATTACHMENT usage）；静态层对象每帧归一化可见性/层序（跨帧残留教训）；stencil 剪裁位平面 ≤8 层，Pop/Reset 先封 pending 批（反剪裁教训）；平铺用裸 RGBA 走 CreateEmptyToData+DataFill（ImageLoadFromMem 要 PNG），
  wrap 字段创建前设 REPEAT；变换用既有 sMAT33（行向量口径，M33Get*/MultM33T 构造复合），
  线宽为屏幕像素不随矩阵缩放；图元实现在 L2 graphics/GN_2Dprims.cpp（CPU 细分→退化 quad 进批，
  零批处理/着色器改动）；耳切对数值退化输入有 guard 兜底（放弃剩余部分，不静默画错）。
