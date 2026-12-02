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
3. **文本剪裁区泄漏（DA-1130-13，已修复）**：`cTEXT_ART::Show` 绘制后 `ScissorRectRemove` 只置
   `scissorDirty`，真正 `vkCmdSetScissor` 推迟到下次绘制；2D 帧末统一 flush，若文本是最后一笔，
   整帧会被裁到文本区——后续图像全消失。修复：`FlushVertexBatch` 绘制前补记待应用的 scissor。
   修复后文本与图像可自由混排（`tests/uiCheck` 有回归站点）。
4. **已知遗留（未根因，如实记录）**：
   - 大字号标题在视口顶部（y≈24）渲染成实心填充块，同字体同参数在底部（y≈660）正常——疑似字体绘制 y 相关缺陷。
     演示可读标题/脚注放底部文本带，顶部用色条标记。
   - 滚动列表自动滚动：headless 下 SetOffsetRatio / 合成滚轮 / 拖动 / RecvInputUiObject 均未能驱动
     `zTextOffset`（GetOffsetRatio 恒 0，GetTotalOffset=-1224 正常）。已修 SetOffsetRatio 缺 zReArrange（DA-1130-14），
     但列表版滚动偏移动画路径仍待排查。演示先呈现静态滚动容器（24 项 + 滚动条，首屏 Item 0..7）。
   两项均登记 DEFECT_ANALYSIS，待后续单独排查，不掩饰为「已完成」。