// gpuCheckSky.h — B9 天空管线 GPU 验收：昼夜天空 / 夜空 / 极光渲染站点。
#ifndef _GN_GPU_CHECK_SKY_H_
#define _GN_GPU_CHECK_SKY_H_

namespace GpuCheck {
// 天空站点：sky.day（白天天空非黑）/ sky.night（夜空星/气辉非黑）/
// sky.aurora（极光绿帘幕可见）/ sky.auroraDelta（极光开关增量，隔离极光贡献）。
void RunSkyChecks();
} // namespace GpuCheck

#endif // _GN_GPU_CHECK_SKY_H_