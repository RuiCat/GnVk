# examples/uiShowcase — UI 组件视觉验收

把一屏 UI 组件（cSLIDER / cSELECT_CALL / cSCROLL_LIST / cUI_GROUP / 色谱）排成面板并随时间动画，
离屏渲染（lavapipe）导出帧序列 → ffmpeg 合成 mp4，做**视觉验收**。与 `tests/uiCheck`
（逻辑/像素断言）互补：uiCheck 验「对不对」，本示例验「看起来对不对」。

## 运行

```bash
make uiShowcaseVideo     # 构建 + 渲染 240 帧 + ffmpeg → .local/video/ui-showcase.mp4
# 或手动：
./build-cmake/uiShowcase --out .local/video/uiShowcase-frames --frames 240 --size 1280 720
ffmpeg -y -framerate 30 -i .local/video/uiShowcase-frames/frame_%05d.png \
  -c:v libx264 -preset slow -crf 20 -pix_fmt yuv420p -movflags +faststart ui-showcase.mp4
```

## 画面内容（1280×720，8s @30fps）

- 左上「滑动条 cSLIDER」：滑满量正弦扫动，下方进度条同步。
- 左下「选择联 cSELECT_CALL」：6 项轮播选中，选中项关注度动画渐变 + 高亮边框 + 中心亮点。
- 右侧「滚动列表 cSCROLL_LIST」：8 行色相循环流动（模拟滚动）。
- 底部「色谱 / 文本」：24 段 HSV 色谱流动 + 文本占位条 + 帧进度条。

## 实测约定（踩坑记录，改渲染前必读）

1. **视口取景范围**：headless 默认 ortho 800×600，**不随离屏目标尺寸走**。首帧必须
   `ViewCur->ReSize(0,0,w,h)`，否则 >800/>600 的内容被裁、坐标缩放错位。
2. **字体先行**：首笔 `OutText` 初始化字体图集/2D 默认纹理，之后 null-img `ImageDraw` 才出像素。
3. **避免高频 font↔image 批交替**：组件的逐项目绘制回调（selectDrawProc/scrollDraw9）
   只用 `ImageDraw`/`LineFrame2dDraw`，**不在回调里混 OutText**——实测高频交替会丢帧
   （末批以外的内容不呈现，画面只剩最后一批）。标题/面板名等低频文本单独画则与图像批共存正常。
   （此现象在 640×400 与 1280×720 均复现；纯 ImageDraw 路径——如 headlessCheck——始终可靠。）