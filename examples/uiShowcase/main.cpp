// examples/uiShowcase/main.cpp — UI 组件视觉验收：离屏渲染一屏 UI 组件并导出帧序列（→ mp4）。
//
// 与 tests/uiCheck（逻辑/像素断言）互补：本示例把 cSLIDER / cSELECT_CALL / cSCROLL_LIST /
// cUI_GROUP / 文本 / 色谱 排成一屏，随时间动画（滑杆扫动、选择联轮播、列表滚动、色谱流动），
// 用 GN_StartRunHeadless 离屏渲染 + GN_GrabFrame 回读写 PNG，交 ffmpeg 合成 mp4 做视觉验收。
//
// 用法: ./build-cmake/uiShowcase --out DIR --frames 240 --size 1280 720
#include <GN.h>
#include <png.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

int gWidth = 1280;
int gHeight = 720;
int gFrames = 240;
const char *gOutDir = ".local/video/uiShowcase-frames";
int gFrame = 0;

// ── PNG 写出（RGBA → RGB）──
bool writePng(const char *path, const unsigned char *rgba, int width, int height) {
    FILE *file = std::fopen(path, "wb");
    if (!file) return false;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png_create_info_struct(png);
    if (!png || !info || setjmp(png_jmpbuf(png))) {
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
        const unsigned char *src = rgba + (size_t)y * width * 4u;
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

// ── 组件实例 ──
GNu::cSLIDER gSlider;
GNu::cSELECT_CALL gSelect;
GNu::cSCROLL_LIST gScroll;
GNu::cUI_GROUP gGroup;

void selectDrawProc(short dx, short dy, short id, float hot, void *us_arg) {
    (void)us_arg;
    // 选中项关注度 hot→1：底色从暗灰渐变到青绿，焦点项更亮。
    unsigned char g = (unsigned char)(64 + hot * 160);
    unsigned int color = 0xFF000000u | ((unsigned int)(40 + hot * 30) << 16) | ((unsigned int)g << 8) | (unsigned char)(70 + hot * 90);
    GNg::ImageDraw(0, dx, dy, 56, 40, color, 0, 0, 0, 0, 0, 0);
    GNg::LineFrame2dDraw(dx, dy, 56, 40, 2, hot > 0.5f ? 0xFF60FFC0u : 0xFF304050u);
    // 选中项中心画一个亮点（纯 ImageDraw，避免字体批与图像批混排丢帧）。
    if (hot > 0.5f) GNg::ImageDraw(0, dx + 24, dy + 16, 8, 8, 0xFFFFFFFFu, 0, 0, 0, 0, 0, 0);
}

int gScrollOffset = 0;
void scrollDraw9(int x, int y, int w, int h, unsigned int color, unsigned int zid,
                 unsigned int vid, bool has_focus, void *us_arg) {
    (void)color; (void)vid; (void)has_focus; (void)us_arg;
    // 行内容随时间流动：色相按 (zid + 帧偏移) 循环，模拟列表滚动。
    int hue = (int)((zid + gScrollOffset) % 12);
    static const unsigned int kHues[12] = {
        0xFFE05050, 0xFFE08050, 0xFFE0C050, 0xFFA0E050, 0xFF50E070, 0xFF50E0B0,
        0xFF50C0E0, 0xFF5080E0, 0xFF7050E0, 0xFFB050E0, 0xFFE050C0, 0xFFE05080};
    GNg::ImageDraw(0, x + 2, y + 2, w - 4, h - 4, kHues[hue], 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, x + 10, y + (h / 2) - 3, 40, 6, 0xFF101418u, 0, 0, 0, 0, 0, 0);
}
void scrollDraw8(int x, int y, int w, int h, unsigned int color, unsigned int zid,
                 unsigned int vid, bool has_focus) {
    scrollDraw9(x, y, w, h, color, zid, vid, has_focus, nullptr);
}

void makeLevel(GNu::sUI_LEVEL &level, short x, short y, short w, short h) {
    std::memset(&level, 0, sizeof(level));
    level.node = &gGroup;
    level.parent = nullptr;
    level.x = x; level.y = y; level.w = w; level.h = h; level.c = 0xFFFFFFFFu;
}

// 面板背景 + 边框 + 标题。
void panel(int x, int y, int w, int h, const char *title) {
    GNg::ImageDraw(0, x, y, w, h, 0xFF182028u, 0, 0, 0, 0, 0, 0);
    GNg::LineFrame2dDraw(x, y, w, h, 2, 0xFF304858u);
    GN::RunRec.aFont.OutText(const_cast<char *>(title), 0, x + 12, y + 8, w - 24, 24, 0xFF80C0FFu);
}

void onFrame(int index) {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) return;
    char path[512];
    std::snprintf(path, sizeof(path), "%s/frame_%05d.png", gOutDir, index);
    writePng(path, rgba, w, h);
    GN_GrabFrameFree(rgba);
    if (index % 30 == 0) std::fprintf(stderr, "[uiShowcase] 帧 %d/%d\n", index, gFrames);
}

} // namespace

extern "C" {

GN_CALL void AppInit() {}
GN_CALL void AppUnInit() {}
GN_CALL void AppRun(uint nTime) { (void)nTime; }
GN_CALL void AppDisplay3D(uint nTime) { (void)nTime; }

GN_CALL void AppDisplay2D(uint nTime) {
    (void)nTime;
    if (!GNg::ViewCur) return;
    const float t = (float)gFrame / 30.0f;

    // 首帧把 2D 视口取景范围设到渲染尺寸：headless 默认 ortho 800×600，不随离屏目标尺寸走，
    // 不设则 >800/>600 的内容被裁掉、坐标缩放错位（视觉验收的关键前提）。
    if (gFrame == 0) GNg::ViewCur->ReSize(0, 0, (short)gWidth, (short)gHeight);
    // 字体先行：首笔 OutText 初始化字体图集/2D 默认纹理（warmup 画在视口外，不可见）。
    // 关键约定（实测）：组件的逐项目绘制回调（selectDrawProc/scrollDraw9）只用 ImageDraw，
    // 不在回调里混 OutText——高频 font↔image 批交替会丢帧（末批以外的内容不呈现）；
    // 标题/面板名等低频文本单独画则与图像批共存正常。
    GN::RunRec.aFont.OutText(const_cast<char *>("."), 0, -8, -8, 4, 4, 0x00000000u);
    GNg::ImageDraw(0, 0, 0, gWidth, gHeight, 0xFF0C1014u, 0, 0, 0, 0, 0, 0);
    GN::RunRec.aFont.OutText(const_cast<char *>("GnVk UI 组件视觉验收"), 0, 40, 24, 700, 40, 0xFFFFFFFFu);
    GN::RunRec.aFont.OutText(const_cast<char *>("cSLIDER · cSELECT_CALL · cSCROLL_LIST · cUI_GROUP · 文本 · 色谱"),
                             0, 40, 64, 1000, 24, 0xFF6080A0u);

    // ── 左上：滑动条（满量程扫动）──
    panel(40, 110, 560, 130, "滑动条 cSLIDER");
    gSlider.x = 70; gSlider.y = 175; gSlider.w = 500; gSlider.h = 28;
    gSlider.SetVolume(0.5f + 0.45f * std::sin(t * 1.2f));
    {
        GNu::sUI_LEVEL lv; makeLevel(lv, 0, 0, (short)gWidth, (short)gHeight);
        GNu::RecvInputUiObject = nullptr;
        gSlider.UpdateRun(16, &lv);
    }
    GNg::ImageDraw(0, 70, 212, (int)(gSlider.GetVolume() * 300), 6, 0xFFA0E0C0u, 0, 0, 0, 0, 0, 0);

    // ── 左下：选择联（轮播选中）──
    panel(40, 260, 560, 150, "选择联 cSELECT_CALL");
    if (gFrame == 0) gSelect.Init(6);
    gSelect.aSelect = (short)((gFrame / 36) % 6);
    {
        GNu::sUI_LEVEL lv; makeLevel(lv, 0, 0, (short)gWidth, (short)gHeight);
        GNg::ViewCur->mouseMX = -100; GNg::ViewCur->mouseMY = -100;
        gSelect.UpdateRun(selectDrawProc, nullptr, false, 70, 320, 40, 84, false, 0.25f);
    }

    // ── 右侧：滚动列表（内容流动）──
    panel(640, 110, 600, 480, "滚动列表 cSCROLL_LIST");
    gScrollOffset = gFrame / 6;
    if (gFrame == 0) {
        gScroll.InitStyleToData(scrollDraw8, 0, 0, 560, 420, false, 560, 48, 8, 0xffffffff, 0);
        gScroll.SetZoningDrawCall(scrollDraw9, nullptr);
    }
    {
        GNu::sUI_LEVEL lv; makeLevel(lv, 660, 150, 560, 420);
        gScroll.x = 0; gScroll.y = 0;
        gScroll.UpdateRun(16, &lv);
    }

    // ── 底部：色谱条 + 文本 ──
    panel(40, 430, 560, 160, "色谱 / 文本");
    for (int i = 0; i < 24; ++i) {
        float h = (float)i / 24.0f + t * 0.1f;
        h = h - std::floor(h);
        // HSV→RGB 简化色谱
        float r = std::fabs(h * 6.0f - 3.0f) - 1.0f;
        float g = 2.0f - std::fabs(h * 6.0f - 2.0f);
        float b = 2.0f - std::fabs(h * 6.0f - 4.0f);
        r = r < 0 ? 0 : (r > 1 ? 1 : r);
        g = g < 0 ? 0 : (g > 1 ? 1 : g);
        b = b < 0 ? 0 : (b > 1 ? 1 : b);
        unsigned int col = 0xFF000000u | ((unsigned)(r * 255) << 16) | ((unsigned)(g * 255) << 8) | (unsigned)(b * 255);
        GNg::ImageDraw(0, 70 + i * 21, 470, 20, 40, col, 0, 0, 0, 0, 0, 0);
    }
    GNg::ImageDraw(0, 70, 540, 480, 8, 0xFFE0E0E0u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 70, 556, 360, 8, 0xFFA0A0A0u, 0, 0, 0, 0, 0, 0);
    // 帧进度条
    GNg::ImageDraw(0, 40, 670, (int)((float)gFrame / gFrames * 600), 6, 0xFF506070u, 0, 0, 0, 0, 0, 0);
    ++gFrame;
}

} // extern "C"

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) gOutDir = argv[++i];
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) gFrames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--size") == 0 && i + 2 < argc) {
            gWidth = std::atoi(argv[++i]);
            gHeight = std::atoi(argv[++i]);
        }
    }
    if (gFrames < 1) gFrames = 1;
    char cmd[512];
    std::snprintf(cmd, sizeof(cmd), "mkdir -p '%s' && rm -f '%s'/*.png", gOutDir, gOutDir);
    if (std::system(cmd) != 0) std::fprintf(stderr, "[uiShowcase] 清理目录失败\n");
    std::fprintf(stderr, "[uiShowcase] %dx%d，%d 帧 → %s\n", gWidth, gHeight, gFrames, gOutDir);
    GN_InitLoadCallBackFunc(AppInit, AppUnInit);
    GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
    if (!GN_StartRunHeadless((short)gWidth, (short)gHeight, gFrames, onFrame)) {
        std::fprintf(stderr, "[uiShowcase] 初始化失败（无 Vulkan 设备？）\n");
        return 2;
    }
    std::printf("[uiShowcase] 完成：%d 帧\n", gFrames);
    return 0;
}