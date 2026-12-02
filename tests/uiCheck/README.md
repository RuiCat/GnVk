# tests/uiCheck — UI 组件验收

无窗口离屏（lavapipe 软件 Vulkan 即可）驱动真实 UI 组件，注入合成鼠标状态，
断言「逻辑状态迁移 + 交互动作回调 + 绘制真的发生（像素回读）」。与 `tests/unit`
的纯 CPU 单测互补：单测验状态机/签名分派，本验收在**真实 2D 渲染帧**里验组件能画出来、
交互能触发。

## 运行

```bash
make uiCheck                 # 构建并运行（退出码 = 失败站点数，0 = 全过）
./build-cmake/uiCheck        # 直接运行
make smoke                   # 已并入冒烟门禁（run_one uiCheck）
```

## 验收站点（15 项）

| 站点 | 验什么 |
|---|---|
| ui.slider.volume / zero / full | `cSLIDER::SetVolume/GetVolume` 满量程往返（w>h 取 w） |
| ui.select.init | `cSELECT_CALL::Init(3)` 选项数与初值 |
| ui.select.action | 合成鼠标点第 2 项 → `aSelect=1`，`UiActionCall` 收到 action=2（选新）与 -1（取消旧） |
| ui.scrolllist.dispatch | 注册 9 参绘制回调后 `UpdateRun` 按 9 参分派、用户参数命中、回调真被调用（DA-1126-15 渲染路径回归） |
| ui.slider.press | 合成左键按紧 + 命中 → `GetState()==2`（按紧态） |
| ui.group.area | `cUI_GROUP::UpdateRun` 后 `GetDrawArea` 有效 |
| ui.text.pixels | 默认字库 `OutText` 区域回读非空（文本绘制真发生） |
| ui.select.pixels | 选中项矩形回读为绿色（关注度动画收敛后） |
| ui.scissor.beforeText | 文本前的红矩形未被「文本剪裁区泄漏」吞掉（DA-1130-13 回归） |
| ui.scissor.afterText | 文本后的绿矩形未被剪裁泄漏吞掉（DA-1130-13 回归） |
| ui.image.lazyDS | 描述符集为空的图按**自身纹理**绘制，不退回白纹理（F3/A3，DA-1202-04 回归） |
| ui.scrolllist.posContract | 列表按 `InitStyleToData/SetPos` 定位，不被 `UpdateRun` 的 parent 拽走（F5/A6） |
| ui.scrolllist.clip | 超出列表边界的行被裁掉，不溢出边框（F6/A7，DA-1202-02 回归） |

## 实现要点 / 已知约定

- 走 `GN_StartRunHeadless(640,400,3,onFrame)`：`AppDisplay2D` 内驱动组件并绘制，
  `onFrame` 末帧 `GN_GrabFrame` 回读像素断言。
- 合成输入：直接写 `GNg::ViewCur->mouseMX/MY`、`GN::Mouse[GM_LEFT]`/`Mouse1[GM_LEFT]`、
  `GNu::RecvInputUiObject`，再调组件 `UpdateRun`。选择联 `cSELECT_CALL::UpdateRun`
  取显式 dx/dy/size/dist 参数，不依赖布局；滑杆/滚动列表需构造 `sUI_LEVEL` 父链
  （父区取全视口 (0,0,w,h)，组件 x/y 即绝对位置，因默认靠边方式 eNEAR_LEFT_TOP 下
  绘制位置 = 组件 x + 父 x）。
- **字体先行**：每帧先 `OutText` 再画 UI 组件。实测 null-img `ImageDraw` 需字体图集/
  2D 默认纹理先初始化才出像素（真实应用 likewise 先备好字库）；故文本绘制放在组件绘制之前。
  这条是 F3（首笔字形落到 `defaultDS` 白纹理）的绕法，见 `docs/UI_REFACTOR_PLAN.md` §3 A3；
  该缺陷修好后本约定可取消（届时 `ui.text.firstGlyph` 站点会守住修复不回退）。
- 选择联每帧都驱动（首帧 cp=true 注入点击，后续 cp=false 保持选中并让关注度动画收敛），
  保证末帧回读时矩形仍在画面上。