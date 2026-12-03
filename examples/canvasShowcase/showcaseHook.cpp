// showcaseHook.cpp — canvas-showcase 的场景钩子装配 + 帧驱动（C7 K3/U4 落地演示）。
//
// 保留式场景：根群组 → ① 绑定 cOBJ2D_CANVAS_DRAW 扩展的群组（场景遍历到它时回调
// OnDrawCanvas，用画布画整段画面）→ ② 普通 eOBJ_IMAGE 子对象（保留式图像路径画一条
// 随 P6 缓动移动的青色条）。子对象顺序保证钩子画面在下、保留式图像在上。
// 每帧：段5 先准备离屏层 → 开屏幕画布会话 → CanvasSceneUpdatePlay 驱动场景 → End。
#include "segments.h"
#include "showcase.h"

namespace {

// 帧上下文桥：OnDrawCanvas 签名冻结为 (cCANVAS2D&)（K3），时间/段号由本帧驱动经文件内
// 指针传入；画布自身不持时间轴（C7 边界）。
showcase::sFrameContext sFrameCtx;
const showcase::sFrameContext *sCtxPtr = nullptr;

// 画布扩展：场景遍历中的钩子回调，把当前帧的整段画面画进传入的画布。
class cShowcaseExt : public GNg::cOBJ2D_CANVAS_DRAW {
  public:
    void OnDrawCanvas(GNg::cCANVAS2D &canvas) override {
        if (sCtxPtr) showcase::drawSegment(canvas, *sCtxPtr);
    }
};

// 场景单例：aExt 先构造、aRoot 后构造 —— 退出析构时 aRoot（子对象 aUsExt）先释放引用，
// aExt 最后按 P<cShowcaseExt> 收回内存（不依赖基类 delete[] 兜底）。
struct sSceneStore {
    P<cShowcaseExt> aExt;
    GNg::cOBJ2D aRoot;
    sSceneStore() : aExt(1) {} // aExt 分配 1 个扩展对象
};

sSceneStore &sceneStore() {
    static sSceneStore store;
    return store;
}

GNg::sIMAGE_OBJ *sSprite = nullptr; // 普通保留式图像子对象内容（非拥有）

// 构建场景树（只一次）：钩子群组在前、普通图像子对象在后。
void buildScene() {
    sSceneStore &store = sceneStore();
    if (store.aRoot.aObj != nullptr) return;
    GNg::cOBJ2D *hookNode = nullptr;
    store.aRoot.aOBJtype = GNg::eOBJ_GROUP;
    store.aRoot.aObj = new GN::sLIST<GNg::cOBJ2D>;
    GN::sLIST<GNg::cOBJ2D> *list = (GN::sLIST<GNg::cOBJ2D> *)store.aRoot.aObj;

    // ① 钩子群组：绑定画布扩展后，C7 场景遍历回调 OnDrawCanvas 画整段画面。
    hookNode = list->add(GNg::cOBJ2D());
    hookNode->aOBJtype = GNg::eOBJ_GROUP;
    hookNode->aObj = new GN::sLIST<GNg::cOBJ2D>;
    hookNode->BindExt(store.aExt);

    // ② 普通保留式图像对象：常规 eOBJ_IMAGE 绘制路径（无扩展），画一条移动青色条。
    GNg::cOBJ2D *imgNode = list->add(GNg::cOBJ2D());
    sSprite = new GNg::sIMAGE_OBJ();
    sSprite->x = 120;
    sSprite->y = 120;
    sSprite->w = 96;
    sSprite->h = 8;
    sSprite->c = 0xFF30E0E0u;
    sSprite->bmode = GNg::eBLEND_NULL;
    imgNode->aOBJtype = GNg::eOBJ_IMAGE;
    imgNode->aObj = sSprite;
}

} // namespace

// 段分发：6 段各自单功能文件实现（segments.h），按帧上下文的段号调用。
void showcase::drawSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx) {
    switch (ctx.aSegment) {
    case 0: drawPathSegment(canvas, ctx); break;
    case 1: drawGradientSegment(canvas, ctx); break;
    case 2: drawClipSegment(canvas, ctx); break;
    case 3: drawCompositeSegment(canvas, ctx); break;
    case 4: drawLayerSegment(canvas, ctx); break;
    case 5: drawAnimationSegment(canvas, ctx); break;
    default: break;
    }
}

void showcase::frameDraw(int frameIndex) {
    buildScene();
    const int clamped = frameIndex % FRAME_COUNT;
    sFrameCtx.aFrame = clamped;
    sFrameCtx.aSegment = clamped / SEGMENT_FRAMES;
    if (sFrameCtx.aSegment >= SEGMENT_COUNT) sFrameCtx.aSegment = SEGMENT_COUNT - 1;
    sFrameCtx.aSegmentTime = (float)(clamped % SEGMENT_FRAMES) / (float)FPS;
    sFrameCtx.aGlobalTime = (float)clamped / (float)FPS;
    sCtxPtr = &sFrameCtx;

    // 保留式子对象（普通场景对象）位置：库 P6 缓动来回移动，证明保留式内容与钩子共存。
    // 注意：headless 下 ViewCur ortho 仍是默认 800×600（帧回读 1280×720），普通 eOBJ_IMAGE
    // 的 HitView 用 ortho 判定，超出 800×600 会被剔除，因此保留式条带限制在该范围内。
    if (sSprite) {
        const float t = GNg::EaseValue(GNg::eEASE_SINE_INOUT, (float)(clamped % 240) / 240.0f);
        sSprite->x = (short)(120.0f + 480.0f * t);
    }

    // 段5 离屏层：必须在屏幕画布会话之前把内容画进离屏目标（参数/机制见 segmentLayer.cpp）。
    if (sFrameCtx.aSegment == 4) prepareLayers(sFrameCtx);

    GNg::cCANVAS2D canvas;
    if (!canvas.CanvasBegin(nullptr)) {
        sCtxPtr = nullptr;
        return;
    }
    GNg::CanvasSceneUpdatePlay(sceneStore().aRoot, canvas, (unsigned int)(1000.0f / (float)FPS));
    canvas.CanvasEnd();
    sCtxPtr = nullptr;
}
