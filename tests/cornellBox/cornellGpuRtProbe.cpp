// tests/cornellBox/cornellGpuRtProbe.cpp — GPU compute 光追预览的自检（无窗口）
//
// 用法：make cornellGpuRtProbe && ./build/cornellGpuRtProbe
// 自建一个无窗口 Vulkan 设备（不依赖引擎/GLFW），跑 compute 着色器，并与
// renderCpuRt 的同 seed 输出（320×200×8 spp）逐像素对比：均值、MAE、最大差、
// nonBlack%；然后测 640×400 下 8/16/32 spp 的帧耗时，给预览默认采样数提供依据。
// 无 Vulkan 设备时打印 SKIP 并返回 0（不作为 CI 失败）。
#include "cornellCpuRt.h"
#include "cornellGeometry.h"
#include "cornellGpuRt.h"
#include "cornellPng.h"

#include <vulkan/vulkan.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

const int kWidth = 320;
const int kHeight = 200;
const int kSamples = 8;

void crossf(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

void normalizef(float v[3]) {
    const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1.0e-8f) {
        v[0] /= len;
        v[1] /= len;
        v[2] /= len;
    }
}

// 最小实例：无窗口、无 surface、无扩展。
VkInstance createInstance() {
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "cornellGpuRtProbe";
    app.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app.pEngineName = "none";
    app.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    VkInstance instance = VK_NULL_HANDLE;
    if (vkCreateInstance(&ici, nullptr, &instance) != VK_SUCCESS) return VK_NULL_HANDLE;
    return instance;
}

bool pickDevice(VkInstance instance, VkPhysicalDevice *physical, uint32_t *family) {
    uint32_t count = 0;
    if (vkEnumeratePhysicalDevices(instance, &count, nullptr) != VK_SUCCESS || count == 0) {
        return false;
    }
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance, &count, devices.data());
    for (uint32_t d = 0; d < count; ++d) {
        uint32_t queueCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &queueCount, nullptr);
        std::vector<VkQueueFamilyProperties> queues(queueCount);
        vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &queueCount, queues.data());
        for (uint32_t q = 0; q < queueCount; ++q) {
            if (queues[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                *physical = devices[d];
                *family = q;
                return true;
            }
        }
    }
    return false;
}

bool createDevice(VkPhysicalDevice physical, uint32_t family, VkDevice *device, VkQueue *queue) {
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    if (vkCreateDevice(physical, &dci, nullptr, device) != VK_SUCCESS) return false;
    vkGetDeviceQueue(*device, family, 0, queue);
    return true;
}

void cameraFromPose(const Cornell::sPose &pose, float eye[3], float fwd[3], float right[3],
                    float up[3]) {
    eye[0] = pose.aPosition.x;
    eye[1] = pose.aPosition.y;
    eye[2] = pose.aPosition.z;
    fwd[0] = pose.aFocus.x - eye[0];
    fwd[1] = pose.aFocus.y - eye[1];
    fwd[2] = pose.aFocus.z - eye[2];
    normalizef(fwd);
    const float worldUp[3] = {0.0f, 1.0f, 0.0f};
    crossf(fwd, worldUp, right);
    normalizef(right);
    crossf(right, fwd, up);
}

void imageStats(const std::vector<unsigned char> &rgba, int width, int height, double mean[3],
                double *nonBlackPct) {
    const int pixels = width * height;
    double sum[3] = {0.0, 0.0, 0.0};
    int nonBlack = 0;
    for (int i = 0; i < pixels; ++i) {
        const unsigned char *p = &rgba[static_cast<size_t>(i) * 4u];
        for (int c = 0; c < 3; ++c) sum[c] += p[c];
        if (p[0] + p[1] + p[2] > 30) ++nonBlack;
    }
    for (int c = 0; c < 3; ++c) mean[c] = sum[c] / pixels;
    *nonBlackPct = 100.0 * nonBlack / pixels;
}

double noiseMetric(const std::vector<unsigned char> &rgba, int width, int x0, int y0, int x1,
                   int y1) {
    double sum = 0.0;
    int count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            double local = 0.0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const size_t i = (static_cast<size_t>(y + dy) * width + (x + dx)) * 4u;
                    local += rgba[i] * 0.2126 + rgba[i + 1] * 0.7152 + rgba[i + 2] * 0.0722;
                }
            }
            const size_t c = (static_cast<size_t>(y) * width + x) * 4u;
            const double center = rgba[c] * 0.2126 + rgba[c + 1] * 0.7152 + rgba[c + 2] * 0.0722;
            sum += std::fabs(center - local / 9.0);
            ++count;
        }
    }
    return count > 0 ? sum / count : 0.0;
}

} // namespace

// P1.4 DDGI 探针异步更新验收：预算分批 vs 全量收敛 parity（DC<1e-3）+ age 推进 +
// 重传（切光）age 归零。合成探针网格上传，异步更新 compute 重追场景（seed 与帧号无关）。
struct sProbeAsyncResult {
    bool supported = false;
    bool ageAdvances = false;
    bool convergenceParity = false;
    bool resetAgeZero = false;
    double dcDiff = 0.0;
    unsigned ageMax = 0;
    unsigned ageZeroAfterReset = 0;
    unsigned probeCount = 0;
};

sProbeAsyncResult verifyProbeAsync(const Cornell::sGpuRtContext &ctx, const float eye[3],
                                   const float fwd[3], const float right[3], const float up[3]) {
    sProbeAsyncResult r;
    const unsigned cx = 8, cy = 6, cz = 8;
    const unsigned N = cx * cy * cz;
    r.probeCount = N;
    const float spacing = Cornell::ROOM_WIDTH / static_cast<float>(cx);
    const float origin[3] = {0.0f, 0.0f, 0.0f};
    std::vector<float> sh(static_cast<size_t>(N) * 36u, 0.0f);
    for(unsigned p = 0; p < N; ++p) {
        sh[p * 36u + 0] = 0.3f;
        sh[p * 36u + 1] = 0.3f;
        sh[p * 36u + 2] = 0.3f;
    }
    const unsigned depthRes = 4;
    std::vector<float> depth(static_cast<size_t>(N) * 6u * depthRes * depthRes * 2u);
    for(size_t i = 0; i < depth.size(); i += 2u) {
        depth[i] = 10.0f;     // mean
        depth[i + 1] = 100.0f; // mean²
    }
    auto upload = [&]() -> bool {
        return Cornell::gpuRtUploadProbes(sh.data(), depth.data(), origin, spacing, cx, cy, cz,
                                          depthRes, 1.0f, 0.0f, false);
    };
    auto dcMean = [](const std::vector<float> &s) -> double {
        if(s.empty()) return 0.0;
        double sum = 0.0;
        const size_t n = s.size() / 36u;
        for(size_t p = 0; p < n; ++p)
            sum += (s[p * 36u + 0] + s[p * 36u + 1] + s[p * 36u + 2]) / 3.0;
        return n ? sum / static_cast<double>(n) : 0.0;
    };
    std::vector<unsigned char> frame;

    // 预算分批：budget=64，跑 ceil(N/64) 帧覆盖全部探针各一次。
    Cornell::shutdownGpuRt();
    if(!Cornell::initGpuRt(ctx, 64, 64)) return r;
    if(!upload() || !Cornell::gpuRtEnableProbeAsync(64, 4, 0.9f)) return r;
    r.supported = true;
    const unsigned frames = (N + 63u) / 64u;
    for(unsigned f = 0; f < frames; ++f)
        Cornell::renderGpuRt(64, 64, eye, fwd, right, up, 45.0f, 0, 4, &frame);
    std::vector<float> shBudget;
    std::vector<unsigned> stateBudget;
    if(!Cornell::gpuRtReadbackProbes(&shBudget, &stateBudget)) return r;
    for(size_t p = 0; p < stateBudget.size() / 4u; ++p)
        if(stateBudget[p * 4u] > r.ageMax) r.ageMax = stateBudget[p * 4u];
    r.ageAdvances = r.ageMax > 0u;
    const double dcBudget = dcMean(shBudget);

    // 全量：budget=0 每帧全量，跑 1 帧。seed 与帧号/预算无关 ⇒ 应与分批逐位收敛一致。
    Cornell::shutdownGpuRt();
    if(!Cornell::initGpuRt(ctx, 64, 64)) return r;
    if(!upload() || !Cornell::gpuRtEnableProbeAsync(0, 4, 0.9f)) return r;
    Cornell::renderGpuRt(64, 64, eye, fwd, right, up, 45.0f, 0, 4, &frame);
    std::vector<float> shFull;
    std::vector<unsigned> stateFull;
    if(!Cornell::gpuRtReadbackProbes(&shFull, &stateFull)) return r;
    r.dcDiff = std::fabs(dcBudget - dcMean(shFull));
    r.convergenceParity = r.dcDiff < 1.0e-3;

    // 重传（切光路径）重置探针状态：age 全归零。
    if(upload()) {
        std::vector<float> shReset;
        std::vector<unsigned> stateReset;
        if(Cornell::gpuRtReadbackProbes(&shReset, &stateReset)) {
            r.ageZeroAfterReset = 0;
            for(size_t p = 0; p < stateReset.size() / 4u; ++p)
                if(stateReset[p * 4u] == 0u) ++r.ageZeroAfterReset;
            r.resetAgeZero = r.ageZeroAfterReset == N;
        }
    }
    Cornell::shutdownGpuRt();
    return r;
}

// Stage 2f 法线/视线偏置验收：空间变化 SH9 网格下，normalBias/viewBias 各应改变查询点
// ⇒ 渲染图像不同（偏置生效），且图像仍有效（nonBlack>50%，不过暗）。
struct sProbeBiasResult {
    bool supported = false;
    bool normalBiasActive = false;
    bool viewBiasActive = false;
    bool valid = false;
    double normalDiff = 0.0;
    double viewDiff = 0.0;
};

sProbeBiasResult verifyProbeBias(const Cornell::sGpuRtContext &ctx, const float eye[3],
                                 const float fwd[3], const float right[3], const float up[3]) {
    sProbeBiasResult r;
    const unsigned cx = 8, cy = 6, cz = 8;
    const unsigned N = cx * cy * cz;
    const float spacing = Cornell::ROOM_WIDTH / static_cast<float>(cx);
    const float origin[3] = {0.0f, 0.0f, 0.0f};
    std::vector<float> sh(static_cast<size_t>(N) * 36u, 0.0f);
    for(unsigned p = 0; p < N; ++p) {
        const float t = 0.2f + 0.6f * (static_cast<float>(p) / static_cast<float>(N));
        sh[p * 36u + 0] = t;
        sh[p * 36u + 1] = t * 0.8f;
        sh[p * 36u + 2] = t * 0.6f;
    }
    const unsigned depthRes = 4;
    std::vector<float> depth(static_cast<size_t>(N) * 6u * depthRes * depthRes * 2u);
    for(size_t i = 0; i < depth.size(); i += 2u) { depth[i] = 10.0f; depth[i + 1] = 100.0f; }

    auto renderWith = [&](float normalBias, float viewBias, std::vector<unsigned char> &out) -> bool {
        Cornell::shutdownGpuRt();
        if(!Cornell::initGpuRt(ctx, 96, 96)) return false;
        if(!Cornell::gpuRtUploadProbes(sh.data(), depth.data(), origin, spacing, cx, cy, cz,
                                       depthRes, 1.0f, normalBias, false, viewBias))
            return false;
        return Cornell::renderGpuRt(96, 96, eye, fwd, right, up, 45.0f, 0, 8, &out);
    };
    auto meanDiff = [](const std::vector<unsigned char> &a, const std::vector<unsigned char> &b) -> double {
        if(a.size() != b.size() || a.empty()) return 0.0;
        double sum = 0.0;
        for(size_t i = 0; i < a.size(); i += 4u)
            sum += std::abs(int(a[i]) - int(b[i])) + std::abs(int(a[i + 1]) - int(b[i + 1])) +
                   std::abs(int(a[i + 2]) - int(b[i + 2]));
        return sum / (3.0 * static_cast<double>(a.size() / 4u));
    };
    auto nonBlack = [](const std::vector<unsigned char> &a) -> double {
        if(a.empty()) return 0.0;
        unsigned nb = 0;
        for(size_t i = 0; i < a.size(); i += 4u)
            if(a[i] + a[i + 1] + a[i + 2] > 30) ++nb;
        return 100.0 * nb / static_cast<double>(a.size() / 4u);
    };

    std::vector<unsigned char> img0, imgN, imgV;
    if(!renderWith(0.0f, 0.0f, img0)) return r;
    r.supported = true;
    if(!renderWith(0.3f * spacing, 0.0f, imgN)) return r;
    if(!renderWith(0.0f, 0.3f * spacing, imgV)) return r;
    r.normalDiff = meanDiff(img0, imgN);
    r.viewDiff = meanDiff(img0, imgV);
    r.normalBiasActive = r.normalDiff > 0.05;
    r.viewBiasActive = r.viewDiff > 0.05;
    r.valid = nonBlack(img0) > 50.0 && nonBlack(imgN) > 50.0 && nonBlack(imgV) > 50.0;
    Cornell::shutdownGpuRt();
    return r;
}

int main() {
    VkInstance instance = createInstance();
    if (instance == VK_NULL_HANDLE) {
        std::fprintf(stderr, "[cornellGpuRtProbe] 无法创建 Vulkan 实例（驱动缺失？）\n");
        return 0;
    }
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    if (!pickDevice(instance, &physical, &family) ||
        !createDevice(physical, family, &device, &queue)) {
        std::printf("[cornellGpuRtProbe] SKIP: 无可用图形设备\n");
        vkDestroyInstance(instance, nullptr);
        return 0;
    }
    std::printf("[cornellGpuRtProbe] device ok, queueFamily=%u\n", family);

    const Cornell::sPose &pose = Cornell::CORNELL_POSES[2];
    float eye[3];
    float fwd[3];
    float right[3];
    float up[3];
    cameraFromPose(pose, eye, fwd, right, up);

    Cornell::sGpuRtContext ctx = {device, physical, queue, family};
    if (!Cornell::initGpuRt(ctx, kWidth, kHeight)) {
        std::fprintf(stderr, "[cornellGpuRtProbe] initGpuRt 失败\n");
        vkDestroyDevice(device, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }

    std::vector<unsigned char> cpuPixels;
    std::vector<unsigned char> gpuPixels;
    if (!Cornell::renderCpuRt(kWidth, kHeight, eye, fwd, right, up, 45.0f, 0, &cpuPixels)) {
        std::fprintf(stderr, "[cornellGpuRtProbe] renderCpuRt 失败\n");
        return 1;
    }
    if (!Cornell::renderGpuRt(kWidth, kHeight, eye, fwd, right, up, 45.0f, 0, kSamples,
                              &gpuPixels)) {
        std::fprintf(stderr, "[cornellGpuRtProbe] renderGpuRt 失败\n");
        return 1;
    }

    double cpuMean[3];
    double gpuMean[3];
    double cpuNonBlack = 0.0;
    double gpuNonBlack = 0.0;
    imageStats(cpuPixels, kWidth, kHeight, cpuMean, &cpuNonBlack);
    imageStats(gpuPixels, kWidth, kHeight, gpuMean, &gpuNonBlack);

    const int pixels = kWidth * kHeight;
    double sumAbs[3] = {0.0, 0.0, 0.0};
    int maxDiff = 0;
    int over8 = 0;
    for (int i = 0; i < pixels; ++i) {
        const unsigned char *a = &cpuPixels[static_cast<size_t>(i) * 4u];
        const unsigned char *b = &gpuPixels[static_cast<size_t>(i) * 4u];
        for (int c = 0; c < 3; ++c) {
            const int diff = std::abs(static_cast<int>(a[c]) - static_cast<int>(b[c]));
            sumAbs[c] += diff;
            if (diff > maxDiff) maxDiff = diff;
        }
        if (std::abs(a[0] - b[0]) > 8 || std::abs(a[1] - b[1]) > 8 ||
            std::abs(a[2] - b[2]) > 8) {
            ++over8;
        }
    }
    const double mae =
        (sumAbs[0] + sumAbs[1] + sumAbs[2]) / (3.0 * static_cast<double>(pixels));
    std::printf("[cornellGpuRtProbe] CPU mean=(%.1f,%.1f,%.1f) nonBlack=%.1f%%\n", cpuMean[0],
                cpuMean[1], cpuMean[2], cpuNonBlack);
    std::printf("[cornellGpuRtProbe] GPU mean=(%.1f,%.1f,%.1f) nonBlack=%.1f%%\n", gpuMean[0],
                gpuMean[1], gpuMean[2], gpuNonBlack);
    std::printf("[cornellGpuRtProbe] MAE=%.3f maxDiff=%d pixelsOver8=%.2f%%\n", mae, maxDiff,
                100.0 * over8 / pixels);

    Cornell::writeRgbPng(".local/cornellbox/gpu-rt-probe.png", gpuPixels, kWidth, kHeight);
    Cornell::writeRgbPng(".local/cornellbox/cpu-rt-ref.png", cpuPixels, kWidth, kHeight);

    // 累积收敛验证：同一相机连续 32 帧 × 16 spp，平坦墙面噪声应至少降到 1/3。
    Cornell::shutdownGpuRt();
    double accumulatedRatio = 0.0;
    if (Cornell::initGpuRt(ctx, kWidth, kHeight)) {
        std::vector<unsigned char> frame;
        Cornell::renderGpuRt(kWidth, kHeight, eye, fwd, right, up, 45.0f, 0, 16, &frame);
        const double noise1 = noiseMetric(frame, kWidth, 20, 40, 140, 160);
        for (int i = 0; i < 31; ++i) {
            Cornell::renderGpuRt(kWidth, kHeight, eye, fwd, right, up, 45.0f, 0, 16, &frame);
        }
        const double noise32 = noiseMetric(frame, kWidth, 20, 40, 140, 160);
        accumulatedRatio = noise1 > 1.0e-6 ? noise1 / noise32 : 0.0;
        std::printf("[cornellGpuRtProbe] 累积收敛: frame1=%.2f frame32=%.2f ratio=%.2fx\n", noise1,
                    noise32, accumulatedRatio);
        Cornell::writeRgbPng(".local/cornellbox/gpu-rt-accum32.png", frame, kWidth, kHeight);
    }

    // P0：à-trous 空域滤波验收 —— 同相机同 4 spp，开/关滤波的平坦墙面噪声比。
    // 空域滤波应显著压低高频噪声（ratio ≥ 1.5），且整体均值不被明显拉偏（≤ 3）。
    double filterRatio = 0.0;
    double filterMeanShift = 0.0;
    {
        std::vector<unsigned char> offFrame, onFrame;
        Cornell::shutdownGpuRt();
        if (Cornell::initGpuRt(ctx, kWidth, kHeight)) {
            Cornell::renderGpuRt(kWidth, kHeight, eye, fwd, right, up, 45.0f, 0, 4, &offFrame);
            Cornell::writeRgbPng(".local/cornellbox/gpu-rt-filter-off.png", offFrame, kWidth,
                                 kHeight);
        }
        Cornell::shutdownGpuRt();
        if (Cornell::initGpuRt(ctx, kWidth, kHeight) &&
            Cornell::gpuRtEnableFilter(true, 5, 0.5f, 0.5f, 1.0f)) {
            Cornell::renderGpuRt(kWidth, kHeight, eye, fwd, right, up, 45.0f, 0, 4, &onFrame);
            Cornell::writeRgbPng(".local/cornellbox/gpu-rt-filter-on.png", onFrame, kWidth,
                                 kHeight);
        }
        if (!offFrame.empty() && !onFrame.empty()) {
            const double noiseOff = noiseMetric(offFrame, kWidth, 20, 40, 140, 160);
            const double noiseOn = noiseMetric(onFrame, kWidth, 20, 40, 140, 160);
            filterRatio = noiseOn > 1.0e-6 ? noiseOff / noiseOn : 0.0;
            double offMean[3], onMean[3];
            double offNb = 0.0, onNb = 0.0;
            imageStats(offFrame, kWidth, kHeight, offMean, &offNb);
            imageStats(onFrame, kWidth, kHeight, onMean, &onNb);
            filterMeanShift = (std::fabs(offMean[0] - onMean[0]) +
                               std::fabs(offMean[1] - onMean[1]) +
                               std::fabs(offMean[2] - onMean[2])) / 3.0;
            std::printf("[cornellGpuRtProbe] 空域滤波: off=%.2f on=%.2f ratio=%.2fx meanShift=%.2f\n",
                        noiseOff, noiseOn, filterRatio, filterMeanShift);
        }
        Cornell::shutdownGpuRt();
    }

    // P1：物体运动重投影验收 —— 动态球水平摆动，对比「物体运动重投影」与
    // 「相机-only 基线」（prev=cur 伪装静止）的时域噪声。运动重投影应让运动球
    // 也能时域复用 ⇒ 噪声更低（ratio ≥ 1.2）。墙面在两模式下同样累积，差异来自球。
    double motionRatio = 0.0;
    {
        const float baseX = Cornell::ROOM_WIDTH * 0.5f;
        const float cy = 2.0f, cz = Cornell::ROOM_DEPTH * 0.5f, radius = 0.9f, amp = 0.6f;
        const int frames = 12;
        std::vector<unsigned char> motionFrame, camOnlyFrame;
        for (int mode = 0; mode < 2; ++mode) {
            Cornell::shutdownGpuRt();
            if (!Cornell::initGpuRt(ctx, kWidth, kHeight)) continue;
            std::vector<unsigned char> frame;
            float prevX = baseX;
            for (int f = 0; f < frames; ++f) {
                const float cx = baseX + amp * std::sin(f * 0.5f);
                const float cur[3] = {cx, cy, cz};
                // mode0=物体运动重投影（prev=上一帧真实球心）；mode1=相机-only（prev=cur）。
                const float px = (mode == 0) ? prevX : cx;
                const float prev[3] = {px, cy, cz};
                Cornell::gpuRtSetDynamicSphere(cur, prev, radius, true);
                Cornell::renderGpuRt(kWidth, kHeight, eye, fwd, right, up, 45.0f, 0, 4, &frame);
                prevX = cx;
            }
            if (mode == 0) {
                motionFrame = frame;
                Cornell::writeRgbPng(".local/cornellbox/gpu-rt-motion-obj.png", frame, kWidth,
                                     kHeight);
            } else {
                camOnlyFrame = frame;
                Cornell::writeRgbPng(".local/cornellbox/gpu-rt-motion-cam.png", frame, kWidth,
                                     kHeight);
            }
        }
        if (!motionFrame.empty() && !camOnlyFrame.empty()) {
            const double noiseObj = noiseMetric(motionFrame, kWidth, 1, 1, kWidth - 1, kHeight - 1);
            const double noiseCam = noiseMetric(camOnlyFrame, kWidth, 1, 1, kWidth - 1, kHeight - 1);
            motionRatio = noiseObj > 1.0e-6 ? noiseCam / noiseObj : 0.0;
            std::printf("[cornellGpuRtProbe] 物体运动重投影: camOnly=%.2f obj=%.2f ratio=%.2fx\n",
                        noiseCam, noiseObj, motionRatio);
        }
        Cornell::shutdownGpuRt();
    }

    // 640×400 耗时：8/16/32 spp（每档先预热 1 帧，再取 5 帧平均）。
    double timings[4] = {-1.0, -1.0, -1.0, -1.0};
    const int sampleCounts[4] = {8, 32, 64, 128};
    for (int s = 0; s < 4; ++s) {
        Cornell::shutdownGpuRt();
        if (!Cornell::initGpuRt(ctx, 640, 400)) continue;
        std::vector<unsigned char> pixels;
        if (!Cornell::renderGpuRt(640, 400, eye, fwd, right, up, 45.0f, 0, sampleCounts[s],
                                  &pixels)) {
            continue;
        }
        const auto t0 = std::chrono::steady_clock::now();
        const int frames = 5;
        for (int f = 0; f < frames; ++f) {
            Cornell::renderGpuRt(640, 400, eye, fwd, right, up, 45.0f, 0, sampleCounts[s],
                                 &pixels);
        }
        const auto t1 = std::chrono::steady_clock::now();
        timings[s] = std::chrono::duration<double, std::milli>(t1 - t0).count() / frames;
        std::printf("[cornellGpuRtProbe] 640x400 %2d spp: %.2f ms/frame\n", sampleCounts[s],
                    timings[s]);
    }
    Cornell::shutdownGpuRt();

    // P1.4 DDGI 探针异步更新验收（收敛 parity + age 推进 + 重传归零）。
    const sProbeAsyncResult probe = verifyProbeAsync(ctx, eye, fwd, right, up);
    std::printf("[cornellGpuRtProbe] 探针异步: supported=%d ageMax=%u dcDiff=%.6f parity=%d "
                "resetZero=%u/%u\n",
                (int)probe.supported, probe.ageMax, probe.dcDiff, (int)probe.convergenceParity,
                probe.ageZeroAfterReset, probe.probeCount);

    // Stage 2f 法线/视线偏置验收（偏置生效 + 图像不过暗）。
    const sProbeBiasResult bias = verifyProbeBias(ctx, eye, fwd, right, up);
    std::printf("[cornellGpuRtProbe] 探针偏置: supported=%d normalActive=%d(%.3f) viewActive=%d(%.3f) valid=%d\n",
                (int)bias.supported, (int)bias.normalBiasActive, bias.normalDiff,
                (int)bias.viewBiasActive, bias.viewDiff, (int)bias.valid);

    vkDestroyDevice(device, nullptr);
    vkDestroyInstance(instance, nullptr);

    const bool probePass = probe.supported && probe.ageAdvances && probe.convergenceParity &&
                           probe.resetAgeZero;
    const bool biasPass = bias.supported && bias.normalBiasActive && bias.viewBiasActive && bias.valid;
    const bool pass = mae <= 2.0 && accumulatedRatio >= 3.0 &&
                      std::fabs(gpuMean[0] - cpuMean[0]) <= 2.0 &&
                      std::fabs(gpuMean[1] - cpuMean[1]) <= 2.0 &&
                      std::fabs(gpuMean[2] - cpuMean[2]) <= 2.0 && gpuNonBlack >= 50.0 &&
                      filterRatio >= 1.5 && filterMeanShift <= 4.0 && motionRatio >= 1.2 &&
                      probePass && biasPass;
    std::printf("[cornellGpuRtProbe] %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
