# 2D 绘图/动画库补全规划

> **状态**：🚧 规划已裁决（2026-12-03）— Q1–Q5 全部拍板（标准公式/stencil/实现/实现/传值，见 §3），可执行。
> 先规划后动代码；每阶段配 `tests/draw2dCheck` 像素断言站点，收尾出可下载 mp4 showcase。
> 与 [UI_REFACTOR_PLAN](UI_REFACTOR_PLAN.md) 的边界：UI 控件/排版/主题（阶段 C）归那边；
> 本文只管 **GNg 2D 绘制面 + 2D 动画基座**（L2 声明 / L3 实现 / core 动画筐）。

## 0. 实测基线（2026-12-03，容器内审计）

### 已有能力（不重做）

| 能力 | 锚点 | 现状 |
|---|---|---|
| quad 一族 | `GN_2Ddraw.h` / `vkDraw2d.cpp` | 纯色/纹理/UV/旋转/任意四顶点/9-slice/粗线段/边框/多范围排布 |
| 文本 | `GN_Font.h` / `GN_FontFT.h` | 位图字库 + FreeType 实时字形，两条路径落到 sTEXT_SET |
| CPU 内存线段 | `GN_2D.h:173` `Draw2DLinesToMem` | 软件光栅化，支持闭合环/剪裁区 |
| 矩形剪裁 | `GN_2D.cpp` `ScissorRectSetup/Remove/Get` | 嵌套栈求交（GN_ScissorState）+ 批级 scissor（DA-1202-02） |
| alpha 掩码 | `ImageDrawMaskRect` + eBLEND 14/5 | DST_ALPHA_MASK / BLACK_MASK 混合当遮罩 |
| TRS 变换 | `sTRANSF2D`（GN_2Dmath.h） | x/y/sx/sy/r；负缩放=镜像；视口映射 cVIEW2D |
| 四角渐变 | `ImageDraw4P` + `gn2d.vert` inColor | 每顶点颜色 GPU 插值 = 双线性渐变 |
| 对象分层 | `GN_2Dscene.h` cOBJPTR::OrderMove | 场景图父层组链表 + 层序移动；绘制序=提交序 |
| **离屏 RT** | `vkRenderTarget.cpp` `sIMAGE::BeginRender/EndRender` | **已存在**，但 msaa/is3d/isnew 三参全被 `(void)` 忽略（名不副实，见 Q3） |
| 关键帧动画 | `GN_Frame.h` cFRAME_RC/cFRAME | 移动/缩放/旋转/颜色/纹理移动/声音事件轴 + 缓动 + 发射器 cFRAME_LAUNCHER |
| 时间轴基座 | `GN_AmCtrl.h` sAM_CTRL | 播放模式/时间重设策略/TRS 运行段 |
| 混合模式 | `vkDraw2d.cpp:75-90` | 15 种实现 6 种（0/1/2/5/11/14），其余**静默** fallback NORMAL |

### 缺口清单（本规划的对象）

| 编号 | 缺口 | 定性 |
|---|---|---|
| G1 | 图元：点/圆/弧/环/多边形/贝塞尔/圆角矩形无独立 API | 能力缺口（2D 底层只有 quad 展开） |
| G2 | 通用 2D 变换栈（3×3/2×3 矩阵 Push/Pop/复合） | 能力缺口（现只有参数式 TRS） |
| G3 | 径向渐变、多色标渐变、图案平铺填充、flood fill | 能力缺口 |
| G4 | 非矩形剪裁（圆角/任意路径掩码） | 能力缺口（现只矩形 scissor + alpha 掩码混合） |
| G5 | 2D 图层合成（离屏层 + 不透明度 + 混合叠回主帧） | 半成品（RT 已有，层系统没有） |
| G6 | 缓动库薄：LINEAR_TYPE 仅 5 个标志（NONE/CENTRE/START/END/DOUBLE） | 能力缺口（无标准 ease 族） |
| G7 | 2D 路径动画（沿样条运动）、2D 动画状态机 | 能力缺口（3D 有 cANIM_STATE_MACHINE/样条，2D 没有） |
| G8 | 9 种混合模式静默 fallback（SOFT_LIGHT/BLACK_MASK_BRIGHT/SHADOW/PHANTOM/DEEPEN/REVERSE/REVERSE_HALF/BRIGHT_MAX/BRIGHT_MODU） | 引擎特有语义，**需原始公式裁决**（Q1） |
| G9 | `TextDraw` 空壳、`ImageDrawDitherBlur` 丢 blur/dither 参数 | 名不副实 API（UI_FIX_PLAN A4 遗留，Q4） |
| G10 | `BeginRender` 忽略 msaa/is3d/isnew | 名不副实 API（Q3） |

## 1. 验收基建（Phase 0）✅ 已落地（2026-12-03）

- `tests/draw2dCheck` 已建：复用 uiCheck 的 lavapipe 离屏 + GN_GrabFrame 回读 harness，
  不驱动 UI，直接画标准图案 → 像素断言。**22 站点全过**（纯色/纹理/四角渐变×3/粗线段×2/
  边框×2/旋转×2/嵌套剪裁×4/6 混合/文本）。
- **sRGB 口径实测登记**：离屏目标 format=50（sRGB），传入颜色按线性解释、写入编码
  （0xE0→241、0x30→120）；首轮 11 站点 FAIL 全是阈值未计编码，按传递函数校准后全绿——
  编码后行为即 golden。四角渐变中心 = 对角线 (c0+c2)/2（两三角形插值）也如实锁住。
- `make draw2dCheck` + smoke 接线（runSamples 15 示例）+ tests/README 站点表同一提交；
  顺带修正 tests/README 三处漂移（uiCheck 10→15、gpuCheck 109→172、ci 组成）。

## 2. 阶段划分（每阶段独立提交、可回滚）

### Phase 1 · 图元补全（G1）✅ 已落地（2026-12-03）

- 8 个新 API：`Draw2DPoint/Draw2DCircle/Draw2DRing/Draw2DArc/Draw2DPolygon/
  Draw2DRoundRect/Draw2DBezier/Draw2DBezierQuad`，声明进 `GN_2Ddraw.h`（L2）。
- **实现落 L2**（`graphics/GN_2Dprims.cpp`，比原计划「实现进 L3」更优）：细分是纯 CPU、
  只调公共 2D API（ImageDraw4P 浮点重载退化 quad / ImageDraw / Draw2DLine 带色重载），
  零 GN_Vk 直引——与画布同纪律，后端无关。
- 顺带把 ImageDraw4P×2/ImageDrawEx/ImageDrawDitherBlur/Draw2DLine(浮点)/TextDraw 声明
  自 vkImageTypes.inc（L3）上提 GN_2Ddraw.h（B0a ③扩展同模式，move-only）。
- 技术口径：圆/弧/环自适应段数（周长 ~4px/段，钳制 [8,128]，弧按扫掠折减）；
  多边形耳切支持凹（O(n²)，数值退化 guard 兜底不静默画错）；贝塞尔 de Casteljau
  自适应细分（弦距 <0.5px 直段化，深度上限 12）；二次升三次复用同一细分。
- 验收：**draw2dCheck 43/43**（22 golden 零回归 + 21 图元站点一次全过）；
  ABI 恰好新增 8 符号、零移除；无 MSAA 硬边口径如实登记。

### Phase 2 · 变换（G2，Q5=传值）✅ 已落地（2026-12-03）

- **实测偏差登记**：引擎已有 `sMAT33`（GN_2Dmath.h）+ 全套构造/复合函数
  （M33GetMove/GetScale/GetRot、MultM33T/L、M33Mult*），**复用之，不新造 sMAT2D**——
  避免重复类型。口径：行向量（p'=p·M，平移在第三行），角度=度，MultM33T(A,B)=A·B=先A后B。
- **无全局状态、无 Push/Pop**：11 个 xf 重载（ImageDraw + ImageDraw4P×2 + 8 图元），
  参数 `const sMAT33 *xf`；顶点在 CPU 批组装时过矩阵（着色器零改动）。
- 旧签名符号保留：实现改 static impl + 旧签名转发 nullptr + 新重载传 xf，
  nullptr 路径逐位不变（golden 22 站点零回归实证）。
- 线宽口径如实登记：描边宽度为屏幕像素，不随矩阵缩放。
- 验收：**draw2dCheck 55/55**（+12 xf 站点：平移/单位阵 parity/绕心旋转/非均匀缩放/
  复合顺序不可交换/圆→椭圆/贝塞尔变换）；**单测 1029/0**（+5 矩阵代数：恒等/rot90/
  Mult 顺序/绕心复合/非均匀缩放）；ABI 新增 11 重载符号、旧符号零移除。

### Phase 3 · 渐变/填充扩展（G3）✅ 已落地（2026-12-03）

- 新 API：`Draw2DRadialGradient`（环带细分+逐顶点色，innerR 内纯色盘，rings 默认 8）、
  `Draw2DLinearGradient`（sGRAD_STOP 多色标条带细分复用四角渐变，水平/垂直；任意方向用 xf 复合）、
  `Draw2DTile`（UV 放大平铺）、`Draw2DFloodFillToMem`（CPU 扫描线 4 连通，8/16/24/32bpp，
  逐通道容差，新色≈种子色时 no-op 防死循环）；基元 `ImageDraw4PColor`（任意 quad+逐顶点色，+xf 重载）。
- 实现在 L2 graphics/GN_2Dgrad.cpp + GN_2D.cpp（flood），零着色器改动、零 GN_Vk 直引。
- 口径如实登记：平铺要求 wrap=REPEAT（创建前设 vkWrapU/V 字段或 ImageLoadFromMem PNG 路径；
  CLAMP 时边缘拉伸不静默改采样器）；ImageLoadFromMem 要 PNG 编码非裸 RGBA（站点实测踩坑登记）；
  渐变色标非单调如实拒绝；径向为环带近似（8 环，中径实测 (193,120,193) 与解析值吻合）。
- 验收：**draw2dCheck 66/66**（+11：径向中心/外缘/中径/内盘、水平三色标、垂直黑白、平铺格/周期）；
  **单测 1034/0**（+5 flood：内部/边界/越界种子/容差/同色 no-op/16bpp）；ABI +6 零移除。

### Phase 4 · 剪裁扩展（G4，Q2=stencil）✅ 已落地（2026-12-03）

- **架构实测修正**：2D 默认路径是主 renderPass（BeginFrame 即进入），overlay 只是 3D 后的叠层——
  stencil 附件（S8_UINT，loadOp=CLEAR）加到**主 pass 与 overlay 两者**（格式一致互相兼容）；
  RT pass 无 stencil → 独立 rtPipeline 组（首次进 RT 时建）。
- 管线契约：sPIPELINE_DESC 扩 aStencilTest/Compare/PassOp/Dynamic/Ref/CompareMask/WriteMask/
  aColorWrite（进缓存键与相等性）；动态态 +3（vkCmdSetStencil*）。管线组：主组 6（stencil 状态
  提供测试关）+ ovClip 6（EQUAL/KEEP 动态）+ ovMaskWrite（REPLACE、colorWriteMask=0）+ RT 6。
- **第五张批表 batchStencil**：与四表同步封批，flush 逐批落地 stencil 命令状态；
  掩码趟立即封批+flush；**flush 游标 vtxOfs2D**（同帧多次 flush 追加上传不覆写——
  顺带修掉既有 RT 多 flush 覆写隐患）。
- API：ClipPath2DPush（多边形耳切）/PushCircle/PushRoundRect/Pop/Reset/Active；
  位平面嵌套 ≤8 层（push 求交：测旧位 EQUAL+写新位 REPLACE；pop 只改测试掩码无需重写）。
- **实测抓到的三个真 bug（登记）**：①新 _Vulkan TU 未先 include <GN.h> → GN_USING_3D 未定义 →
  vkContext.inc 布局分歧（ODR），extent 读出 0——_Vulkan 源文件必须先含 GN.h（既有纪律，
  新文件违反即炸）；②pass 加附件后 clearValueCount 必须给全（stencil CLEAR 值缺失）；
  ③**Pop/Reset 不封 pending 批 → 反剪裁**（批按封批时状态绘制，DA-1202-02 同类教训第三次应验：
  任何全局绘制状态变更前必须先封批）。
- 验收：**draw2dCheck 79/79**（+10：圆/圆角/三角形内外、pop 恢复、嵌套求交、pop 恢复外层、
  掩码不污染颜色）；**golden 69 站点零回归**；单测 1050/0；ABI +10（6 公开 + 4 弱模板）/ -1（BatchSwitchScissor 收为 GN_VK_INTERNAL 隐藏，内部封批函数可见性收敛，如实登记）。

### Phase 5 · 图层合成（G5，Q3=实现）✅ 已落地（2026-12-03）

- **BeginRender 三参落地**：RT pass/管线按 (samples,is3d,load) 变体缓存（≤8）；
  msaa∈{1,2,4} 用独立多重采样图 + resolve 到目标；isnew=true→CLEAR / false→LOAD
  （**默认参 false→true 保旧行为恒 CLEAR 逐位一致**，显式 false 现在真正保留）；
  is3d 加 D32 深度附件（2D 管线深度测试关）。
- **边界如实登记**：①MSAA+LOAD 组合退化 CLEAR（多重采样瞬态缓冲无法继承旧内容）；
  ②is3d 只落 depth 附件与 pass 分流基础设施，3D 网格绘制入口接 RT 留后续（需 3D 管线
  对 RT pass 兼容）；③RT 辅助图（MSAA/depth）按尺寸缓存，BeginFrame fence 后重建安全。
- **实测修掉既有隐患**：EndRTRenderPass 旧用主 pass（loadOp=CLEAR）返回——每次 RT 往返
  把之前画的全清掉（多 RT 帧必炸）；改用 overlay pass（颜色 LOAD 保留 + stencil CLEAR），
  并同步复位 clip 状态/管线缓存。
- `cLAYER2D`（离屏目标+opacity+blend+可见性+位置，Begin/End/Draw）+ `cLAYER2D_STACK`
  （Add/Remove/MoveOrder/DrawComposite），L2 graphics/GN_2Dlayer，零 GN_Vk。
- 验收：**draw2dCheck 87/87**（+8：isnew LOAD/CLEAR、msaa 边缘覆盖 vs 1x 硬边、层混合/
  层序交换/隐藏层/不污染主帧）；golden 79 零回归；单测 1050/0；ABI 新增见 changes.md。
- **测试教训登记**：静态层对象跨帧残留（可见性/层序）会污染下一帧——多帧验收里静态
  状态必须每帧归一化（与状态机触发器帧末清空同道理）。

### Phase 6 · 动画库补全（G6/G7）✅ 已落地（2026-12-03）

- **缓动族**：`eEASE_TYPE` 31 值（linear + quad/cubic/quart/quint/sine/expo/circ/back/
  elastic/bounce × In/Out/InOut，Penner 公开公式）+ `EaseValue`/`LinearWithEase`，
  落 core/GN_Linear；**旧 LINEAR_TYPE 5 标志并存不替换**（sAM_CTRL 既有路径逐位不变）；
  t 钳制端点锚定，back/elastic 中段过冲如实保留，未知类型退化线性。
- **2D 路径动画**：`SampleSpline2D`（Catmull-Rom 穿控制点/闭合 + 三次贝塞尔链 count=3k+1）
  + `cPATH_ANIM2D`（时长/缓动/循环/Restart，纯 CPU），落 graphics/GN_2Dpath（L2，
  位置输出由调用方应用到 cFRAME/cOBJ2D——比原计划「进 core」更优，不新增 L1→L2 接缝）。
- **2D 状态机**：`cANIM_STATE_MACHINE2D`（graphics/GN_AnimStateMachine2D），参照 3D 语义：
  状态持 cFRAME_RC*（非拥有）、参数转换/触发器转换（复用 GN3d::sANIM_PARAMS/eANIM_COMPARE）、
  exitTime 门槛、优先级、级联上限 4、归一化时间事件（loop 回绕）、触发器帧末清空、
  dt<=0/NaN 转换照常评估；驱动 PlayFrame（双时间轴教训同 3D）。
  **边界如实登记：2D 切换即时无 crossFade**（cFRAME 无混合播放器）。
- 验收：**单测 1050/0**（+16：缓动端点/已知值/过冲/bounce/桥接，样条穿点/闭合/贝塞尔中点/
  非法拒绝/动画器推进循环缓动，状态机参数/触发器/exitTime/事件/Finished/零 dt）；
  **draw2dCheck 69/69**（+3：路径动画 t=0.48 位置、终点无标记、状态机切态画红）；
  ABI 新增见 changes.md、旧符号零移除。

### Phase 7 · 混合模式与名不副实 API（G8/G9）✅ 完整落地（2026-12-03）

**架构事实（实测）**：可分离 Photoshop 混合分两类——
- **固定功能可表达**：screen=1-(1-s)(1-d)（因子 ONE/ONE_MINUS_SRC_COLOR）、darken=min（blendOp MIN）、
  lighten=max（MAX）、multiply/add（已有）。无需读 dst。
- **必须片元读 dst**：soft-light/hard-light/color-dodge/color-burn/difference/exclusion——
  固定功能因子/算子无法表达，需 **input attachment 反馈环**（render pass 自依赖 + GENERAL 布局）。

**本轮落地（固定功能层 + TextDraw）**：
- sPIPELINE_DESC 扩 aBlendOp/aBlendOpAlpha（进缓存键）；新增 pipelineScreen/pipelineDarken。
- 映射（数学精确/语义明确，**不猜**）：REVERSE(9) 反差乘=screen（逆乘=screen 数学恒等）、
  SHADOW(6) 黑影=darken、DEEPEN(8) 颜色叠加深=darken。Select2DPipeline 分流；resize 重建。
- TextDraw（Q4）：接 cTEXT_ART::OutText，textArt 空回退 GN::RunRec.aFont（签名不动）。
- 验收：draw2dCheck 90/90（+3：screen=(225,225,225)/darken=(165,165,165) 与解析值吻合、
  TextDraw 63 亮像素）；golden 87 零回归。

**着色器反馈层（用户裁决接受架构，已落地验证）**：
- 6 种可分离混合（3/4/7/10/12/13）：主 2D pass 颜色附件改 GENERAL + 同图 input attachment
  + 自依赖 BY_REGION；gn2d_blend.frag 用 subpassLoad 读 dst 做 W3C 公式（spec constant 选模式）；
  专用 blendDescriptorLayout（binding2 input attachment）+ blendDS（每 draw 更新当前帧视图）
  + 6 spec 管线；立即绘制（layout 含 input binding 不兼容主批 flush）。
- **映射（W3C 标准公式，引擎语义→标准模式如实登记）**：SOFT_LIGHT3→soft-light、
  BRIGHT_MAX12→hard-light、BRIGHT_MODU13→color-dodge、BLACK_MASK_BRIGHT4→screen、
  PHANTOM7→color-burn（近似）、REVERSE_HALF10→exclusion。
- **实测真因登记**：反馈环崩溃根因是离屏/swapchain 图缺 VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT
  （非 lavapipe 限制）——补 usage 后 lavapipe 反馈环完全可用，golden 零回归。
- ImageDrawDitherBlur（Q4）：专用 gn2d_ditherblur.frag（源纹理 3×3 高斯 + Bayer 4×4 抖动，
  push constant texel/blur/dither）+ 独立管线立即绘制。
- 验收：**draw2dCheck 98/98**（6 可分离混合命中 W3C 解析值 soft165/hard208/dodge255/
  screen233/burn15/excl206 + screen/darken 固定功能 + DitherBlur + TextDraw）；golden 92 零回归；
  单测 1050/0；ABI 零变化。**库规划 P0–P7 全部落地。**

## 3. 裁决记录（2026-12-03 用户拍板，全部已决）

| 编号 | 问题 | **裁决** | 对设计的影响 |
|---|---|---|---|
| Q1 | 9 种混合模式的公式来源 | **标准公式** | 按公开标准（W3C Compositing / Photoshop 标准混合数学）实现；每个枚举映射到对应标准公式，映射关系与公式出处写进着色器注释与台账；无标准对应物的引擎特有语义（如 PHANTOM）选最接近的标准公式并如实标注近似 |
| Q2 | 任意掩码路线 | **stencil** | 2D overlay pass 增 stencil 附件，管线契约（GN_Pipeline.h）扩 stencil 状态；掩码写入/测试分趟；代价高于 alpha 掩码但支持任意路径精确剪裁 |
| Q3 | BeginRender 被忽略的 msaa/is3d/isnew | **实现** | 三参落地：msaa 采样数、2D/3D 通道选择、isnew 清空语义；RT 帧缓冲按参数重建 |
| Q4 | TextDraw / ImageDrawDitherBlur | **实现** | TextDraw 接 cTEXT_ART 路径；DitherBlur 实现抖动+模糊（有序抖动矩阵 + 可分离高斯/盒式模糊，公式公开标准） |
| Q5 | 变换栈 API 形态 | **传值** | 不做全局矩阵栈；sMAT2D 为纯值类型 + 纯函数复合（Mult/Translate/Rotate/Scale），绘制 API 增可选 `const sMAT2D *xf` 参数（默认 nullptr=恒等），调用方显式传矩阵 |

## 4. 横切约束

- **ABI**：只新增 API，旧签名零变化；新增导出逐批登记 abi/changes.md；
  批处理/顶点布局改动必须先过 Phase 0 golden parity。
- **分层**：新声明进 L2（GN_2Ddraw.h 族），实现进 L3；core 动画族不反向 include graphics
  （B0a 白名单接缝不新增）；头自含（headers.sh --strict 已阻断）。
- **门禁**：每阶段 `make ci` 全绿；draw2dCheck 站点只增不减；lavapipe 离屏验收，
  真机视觉项如实标「需桌面」。
- **收尾产物**：`2d-library-showcase.mp4`（图元/渐变/变换/图层/动画各一段，720p，可下载）。

## 5. 与其他文档的关系

- [UI_REFACTOR_PLAN](UI_REFACTOR_PLAN.md)：UI 控件层消费方；其阶段 C（主题/输入快照/排版 256 限）不在本文。
- [REMAINING_GAPS](REMAINING_GAPS.md)：G8/G9/G10 与既有 F1/F2 台账同源，实现后销账。
- [VK_LAYER_SPLIT](VK_LAYER_SPLIT.md)：若 Phase 3/4 需要新着色器，按 V1 模块模式落 modules/。
- 建议顺序：Phase 0 → 1 → 2 → 3 → 6 → 4 → 5 → 7（图元/变换/渐变/动画先行；
  裁决已全决，stencil 剪裁与 RT 参数实现按序进入，混合模式批最后）。
