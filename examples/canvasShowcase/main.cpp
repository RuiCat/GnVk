// examples/canvasShowcase/main.cpp — canvas-showcase 入口：720p headless 逐帧 PNG。
//
// 6 段 × 60 帧（30fps、12s）：路径 / 渐变 / 剪裁 / 合成 / 离屏层 / 动画；内容由 C7 场景
// 钩子（cOBJ2D_CANVAS_DRAW）在场景遍历中用画布 API 绘制，动画段由库 P6 样条/缓动驱动。
// 输出 PNG 序列到 --out（默认 .local/video/canvasShowcase-frames），ffmpeg 编码命令见
// tests/README.md。复用 examples/physicsVideo 的 headless + PNG 写法。
//
// 删除纪律：不删除任何已有文件；旧帧移动到 <out>/.stale/<UTC 时间戳>/ 下（可追溯）。
#include "showcase.h"

#include <png.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

namespace {

int gFrames = showcase::FRAME_COUNT;
const char *gOutDir = ".local/video/canvasShowcase-frames";
int gFrameCursor = 0;
int gWriteFailures = 0; // PNG 写失败计数（非 0 时进程退出码非 0，避免静默丢帧）

// RGBA8（从上到下）→ RGB PNG（物理视频同款，压缩等级 3 速度优先）。
bool writePng(const char *path, const unsigned char *rgba, int width, int height) {
    std::FILE *file = std::fopen(path, "wb");
    if (file == nullptr) return false;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (png == nullptr) {
        std::fclose(file);
        return false;
    }
    png_infop info = png_create_info_struct(png);
    if (info == nullptr) {
        png_destroy_write_struct(&png, nullptr);
        std::fclose(file);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        std::fclose(file);
        return false;
    }
    png_init_io(png, file);
    png_set_IHDR(png, info, (png_uint_32)width, (png_uint_32)height, 8, PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_set_compression_level(png, 3);
    png_write_info(png, info);
    std::vector<png_byte> row((size_t)width * 3u);
    for (int y = 0; y < height; ++y) {
        const unsigned char *src = rgba + (size_t)y * (size_t)width * 4u;
        for (int x = 0; x < width; ++x) {
            row[(size_t)x * 3u + 0u] = src[(size_t)x * 4u + 0u];
            row[(size_t)x * 3u + 1u] = src[(size_t)x * 4u + 1u];
            row[(size_t)x * 3u + 2u] = src[(size_t)x * 4u + 2u];
        }
        png_write_row(png, row.data());
    }
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    std::fclose(file);
    return true;
}

void onFrame(int index) {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (rgba == nullptr || w <= 0 || h <= 0) {
        std::fprintf(stderr, "[canvasShowcase] 第 %d 帧回读失败\n", index);
        return;
    }
    char path[512];
    std::snprintf(path, sizeof(path), "%s/frame_%05d.png", gOutDir, index);
    if (!writePng(path, rgba, w, h)) {
        ++gWriteFailures;
        std::fprintf(stderr, "[canvasShowcase] 写 %s 失败\n", path);
    }
    GN_GrabFrameFree(rgba);
    if (index % 30 == 0) std::fprintf(stderr, "[canvasShowcase] 帧 %d/%d\n", index, gFrames);
}

} // namespace

extern "C" {

GN_CALL void AppInit() {}
GN_CALL void AppUnInit() {}
GN_CALL void AppRun(uint nTime) { (void)nTime; }
GN_CALL void AppDisplay3D(uint nTime) { (void)nTime; }

GN_CALL void AppDisplay2D(uint nTime) {
    (void)nTime;
    // 字体图集先行（画布文本走 GN::RunRec.aFont；首帧建图集，随后被整幅背景覆盖）。
    static bool sFontWarm = false;
    if (!sFontWarm) {
        GN::RunRec.aFont.OutText("warmup", 0, 480, 20, 120, 20, 0xFFFFFFFFu);
        sFontWarm = true;
    }
    showcase::frameDraw(gFrameCursor++);
}

} // extern "C"

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            gOutDir = argv[++i];
        } else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            gFrames = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--size") == 0 && i + 2 < argc) {
            const int w = std::atoi(argv[++i]);
            const int h = std::atoi(argv[++i]);
            if (w > 0 && h > 0) {
                std::fprintf(stderr, "[canvasShowcase] 注意：--size 覆盖仅用于调试，验收固定 1280x720\n");
            }
        } else if (std::strcmp(argv[i], "--verbose") == 0) {
            // 保留参数（与其它示例命令行一致）。
        }
    }
    if (gFrames < 1) gFrames = 1;

    // 输出目录 + 旧帧非删除式归档（移到 .stale/<时间戳>，保证 ffmpeg 输入序列干净）。
    char cmd[768];
    const long long stamp = (long long)std::time(nullptr);
    std::snprintf(cmd, sizeof(cmd),
                  "mkdir -p '%s' && mkdir -p '%s'/.stale/%lld && "
                  "mv '%s'/frame_*.png '%s'/.stale/%lld/ 2>/dev/null; true",
                  gOutDir, gOutDir, stamp, gOutDir, gOutDir, stamp);
    if (std::system(cmd) != 0) std::fprintf(stderr, "[canvasShowcase] 输出目录准备失败\n");

    std::fprintf(stderr,
                 "[canvasShowcase] %dx%d，%d 帧 @%dfps，%d 段（每段 %d 帧）→ %s\n",
                 showcase::VIEW_W, showcase::VIEW_H, gFrames, showcase::FPS,
                 showcase::SEGMENT_COUNT, showcase::SEGMENT_FRAMES, gOutDir);

    GN_InitLoadCallBackFunc(AppInit, AppUnInit);
    GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
    const bool ok = GN_StartRunHeadless((short)showcase::VIEW_W, (short)showcase::VIEW_H,
                                        gFrames, onFrame);
    if (!ok) {
        std::fprintf(stderr, "[canvasShowcase] 初始化失败（无 Vulkan 设备？）\n");
        return 2;
    }
    std::printf("[canvasShowcase] 完成：%d 帧 → %s\n", gFrames, gOutDir);
    std::printf("[canvasShowcase] 段帧数：PATH=%d GRADIENT=%d CLIP=%d COMPOSITE=%d LAYER=%d "
                "ANIMATION=%d（合计 %d）\n",
                showcase::SEGMENT_FRAMES, showcase::SEGMENT_FRAMES, showcase::SEGMENT_FRAMES,
                showcase::SEGMENT_FRAMES, showcase::SEGMENT_FRAMES, showcase::SEGMENT_FRAMES,
                showcase::FRAME_COUNT);
    if (gWriteFailures > 0) {
        std::fprintf(stderr, "[canvasShowcase] %d 帧 PNG 写失败\n", gWriteFailures);
        return 1;
    }
    return 0;
}
