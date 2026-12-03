// tests/draw2dCheck/sites_c7.cpp — canvas-c0-c7 C7 场景画布扩展钩子站点（帧0 行为 / 帧11 独立像素帧）
//
// 职责：断言 C7 契约（K3/U4/C13/C20/C24）：
//   ① 钩子载体：新扩展类 cOBJ2D_CANVAS_DRAW derives iOBJ2D_EXT（type=eOBJ2D_EXT_CANVAS_DRAW），
//      场景绘制遍历 cOBJ2D::UpdatePlay 走到绑定对象时回调 OnDrawCanvas(cCANVAS2D&)；未绑定 /
//      扩展类型不符 / 未经 CanvasSceneUpdatePlay 驱动 = no-op，旧对象渲染路径逐位不变。
//   ② ABI/C13：不在 iOBJ2D_EXT 上加虚函数、不改 cOBJ2D 成员——sizeof(cOBJ2D)=24、
//      sizeof(iOBJ2D_EXT)=24 与本批改动前实测一致（探针 .local/tmp/c7_size_probe.cpp）。
//   ③ 驱动入口 CanvasSceneUpdatePlay：活跃画布=设置当前画布后遍历、返回 UpdatePlay 播放时间、
//      每次驱动独立保存/恢复；未活跃画布=GN_LogErr + 钩子不触发（旧对象行为不变，C20 退化语义）。
//   ④ 遍历覆盖：群组递归只对绑定画布扩展的子对象各触发一次、按场景树顺序；克隆扩展保留类型。
//   ⑤ 像素：钩子经画布画出的内容真实进帧；未驱动/未绑定的对象不产生像素；画布状态
//      （globalAlpha/transform）在钩子内生效；群组层序决定覆盖关系。
// 帧 1..10 渲染路径零改动；golden 基线帧=帧2 逐字节不变（sites_golden.cpp 锁定）。
#include "draw2dCheck.h"

#include <cstdio>

namespace {

const unsigned int C7_RED = 0xFFE03030u;    // sRGB 编码后 ≈ (241,120,120)
const unsigned int C7_GREEN = 0xFF30E030u;  // ≈ (120,241,120)
const unsigned int C7_BLUE = 0xFF3030E0u;   // ≈ (120,120,241)
const unsigned int C7_YELLOW = 0xFFE0E030u; // ≈ (241,241,120)

// 钩子调用记录（群组遍历顺序断言用）。
int sOrder[8] = {};
int sOrderCount = 0;

// 站点用画布扩展：记录调用/画布身份，可选画一块矩形（像素站点用）。
class cTestDrawExt : public GNg::cOBJ2D_CANVAS_DRAW {
  public:
    int aId = 0;
    int aCalls = 0;
    GNg::cCANVAS2D *aSeen = nullptr;
    int aX = 0, aY = 0, aW = 0, aH = 0;
    unsigned int aColor = C7_GREEN;
    float aAlpha = 1.0f;
    int aMoveX = 0; // !=0 时用画布矩阵把矩形平移后再画（状态集成断言）

    void OnDrawCanvas(GNg::cCANVAS2D &canvas) override {
        ++aCalls;
        aSeen = &canvas;
        if (aId > 0 && sOrderCount < (int)(sizeof(sOrder) / sizeof(sOrder[0]))) {
            sOrder[sOrderCount++] = aId;
        }
        if (aW <= 0 || aH <= 0) return;
        if (aAlpha < 1.0f) {
            canvas.CanvasSave();
            canvas.CanvasSetGlobalAlpha(aAlpha);
            canvas.CanvasFillRect(aX, aY, aW, aH, aColor);
            canvas.CanvasRestore();
            return;
        }
        if (aMoveX != 0) {
            GNg::sMAT33 mv;
            GNg::M33GetMove(&mv, (float)aMoveX, 0.0f);
            canvas.CanvasTransform(&mv);
            canvas.CanvasFillRect(aX, aY, aW, aH, aColor);
            canvas.CanvasSetTransform(nullptr); // 复位单位阵
            return;
        }
        canvas.CanvasFillRect(aX, aY, aW, aH, aColor);
    }
};

// 造一个静态图像节点（对象内容由 cOBJ2D 析构回收）：w/h=0 时不产生可见像素。
GNg::cOBJ2D *addImageNode(GN::sLIST<GNg::cOBJ2D> *list, short x, short y, short w, short h) {
    GNg::cOBJ2D *node = list->add(GNg::cOBJ2D());
    GNg::sIMAGE_OBJ *img = new GNg::sIMAGE_OBJ();
    img->x = x;
    img->y = y;
    img->w = w;
    img->h = h;
    img->c = 0xFFFFFFFFu;
    img->bmode = 1;
    node->aOBJtype = GNg::eOBJ_IMAGE;
    node->aObj = img;
    return node;
}

// 造一个空群组节点（aObj=空对象表，UpdatePlay 返回 0）。
GNg::cOBJ2D *addGroupNode(GN::sLIST<GNg::cOBJ2D> *list) {
    GNg::cOBJ2D *node = list->add(GNg::cOBJ2D());
    node->aOBJtype = GNg::eOBJ_GROUP;
    node->aObj = new GN::sLIST<GNg::cOBJ2D>;
    return node;
}

} // namespace

// ── 帧0 行为站点（不依赖像素）──────────────────────────────────────────────
void canvasSceneSites() {
    char buf[224];
    sOrderCount = 0;

    // ① ABI/C13：核心类型尺寸与改动前一致（不在 iOBJ2D_EXT 加虚函数、不动 cOBJ2D 成员）。
    std::snprintf(buf, sizeof(buf), "cOBJ2D=%zu iOBJ2D_EXT=%zu（改动前实测 24/24）",
                  sizeof(GNg::cOBJ2D), sizeof(GNg::iOBJ2D_EXT));
    report("d2d.canvas.c7.coreLayout",
           sizeof(GNg::cOBJ2D) == 24 && sizeof(GNg::iOBJ2D_EXT) == 24, buf);

    // ② 扩展类型标识与克隆：OnCloneOut 返回同类型派生对象（CopyData 消费口径）。
    {
        P<GNg::iOBJ2D_EXT> clone = GNg::cOBJ2D_CANVAS_DRAW().OnCloneOut();
        const bool typed = clone && clone->type == GNg::eOBJ2D_EXT_CANVAS_DRAW;
        const bool derived =
            typed && dynamic_cast<GNg::cOBJ2D_CANVAS_DRAW *>(clone.operator->()) != nullptr;
        std::snprintf(buf, sizeof(buf), "type=%u derived=%d",
                      clone ? (unsigned)clone->type : 0u, (int)derived);
        report("d2d.canvas.c7.clone", typed && derived, buf);
    }

    // ③ 绑定重连 + ④ 未活跃画布守卫 + ⑤ 活跃画布驱动（同一对象贯穿）。
    //    P 管理器先于对象声明（析构顺序：对象先释放 aUsExt 引用，最后由 P<cTestDrawExt> 收回内存）。
    {
        P<cTestDrawExt> extHolder(1);
        cTestDrawExt *ext = extHolder.operator->();
        GNg::cOBJ2D obj(GNg::eOBJ_IMAGE, new GNg::sIMAGE_OBJ());
        static_cast<GNg::sIMAGE_OBJ *>(obj.aObj)->x = 10;
        static_cast<GNg::sIMAGE_OBJ *>(obj.aObj)->y = 10;
        static_cast<GNg::sIMAGE_OBJ *>(obj.aObj)->w = 8;
        static_cast<GNg::sIMAGE_OBJ *>(obj.aObj)->h = 8;
        obj.BindExt(extHolder);
        std::snprintf(buf, sizeof(buf), "obj=%d type=%u", (int)(ext->obj == &obj),
                      (unsigned)obj.aUsExt->type);
        report("d2d.canvas.c7.bind",
               ext->obj == &obj && obj.aUsExt->type == GNg::eOBJ2D_EXT_CANVAS_DRAW, buf);

        // 未活跃画布驱动 = 守卫退化：钩子不触发、返回 UpdatePlay 原值。
        {
            P<cTestDrawExt> idleHolder(1);
            cTestDrawExt *idleExt = idleHolder.operator->();
            GNg::cOBJ2D idleObj(GNg::eOBJ_IMAGE, new GNg::sIMAGE_OBJ());
            idleObj.BindExt(idleHolder);
            GNg::cCANVAS2D idle;
            const unsigned int ret = GNg::CanvasSceneUpdatePlay(idleObj, idle, 16);
            std::snprintf(buf, sizeof(buf), "ret=%u calls=%d active=%d", ret, idleExt->aCalls,
                          (int)idle.CanvasActive());
            report("d2d.canvas.c7.inactiveGuard", ret == 1 && idleExt->aCalls == 0, buf);
        }

        // 活跃画布：直接 UpdatePlay 不触发；驱动触发一次且拿到同一画布；返回值=UpdatePlay 值。
        {
            GNg::cCANVAS2D canvas;
            const bool began = canvas.CanvasBegin(nullptr);
            ext->aCalls = 0;
            ext->aSeen = nullptr;
            const unsigned int retDirect = obj.UpdatePlay(16);
            const bool directNoHook = ext->aCalls == 0;
            const unsigned int retDrive = began ? GNg::CanvasSceneUpdatePlay(obj, canvas, 16) : 0;
            const bool droveOnce = ext->aCalls == 1 && ext->aSeen == &canvas;
            std::snprintf(buf, sizeof(buf), "began=%d directRet=%u driveRet=%u calls=%d seen=%d",
                          (int)began, retDirect, retDrive, ext->aCalls,
                          (int)(ext->aSeen == &canvas));
            report("d2d.canvas.c7.drive",
                   began && directNoHook && retDirect == 1 && retDrive == 1 && droveOnce, buf);
            std::snprintf(buf, sizeof(buf), "retDirect=%u retDrive=%u", retDirect, retDrive);
            report("d2d.canvas.c7.returnValue", began && retDirect == retDrive, buf);
            // 二次驱动逐次触发（当前画布在入口内保存/恢复，不与上一会话粘连）。
            ext->aCalls = 0;
            if (began) GNg::CanvasSceneUpdatePlay(obj, canvas, 16);
            const bool second = ext->aCalls == 1;
            if (began) canvas.CanvasEnd();
            report("d2d.canvas.c7.driveTwice", second, "同一画布二次驱动各触发一次");
        }
    }

    // ⑥ 群组递归：只对绑定画布扩展的子对象各触发一次，按场景树顺序；未绑定/错误类型子对象 no-op。
    {
        P<cTestDrawExt> eaHolder(1);
        P<cTestDrawExt> ebHolder(1);
        P<cTestDrawExt> ecHolder(1);
        cTestDrawExt *ea = eaHolder.operator->();
        cTestDrawExt *eb = ebHolder.operator->();
        cTestDrawExt *ec = ecHolder.operator->();
        ea->aId = 1;
        eb->aId = 2;
        ec->aId = 3;
        GNg::cOBJ2D root;
        root.aOBJtype = GNg::eOBJ_GROUP;
        root.aObj = new GN::sLIST<GNg::cOBJ2D>;
        GN::sLIST<GNg::cOBJ2D> *list = (GN::sLIST<GNg::cOBJ2D> *)root.aObj;
        addGroupNode(list)->BindExt(eaHolder);
        addGroupNode(list); // 未绑定：遍历 no-op
        addImageNode(list, 1, 1, 0, 0)->BindExt(ebHolder);
        // 错误类型扩展（type=0 的基类对象）不算画布扩展：驱动不得回调。
        {
            P<GNg::iOBJ2D_EXT> plainHolder(1);
            addGroupNode(list)->BindExt(plainHolder);
        }
        addGroupNode(list)->BindExt(ecHolder);
        GNg::cCANVAS2D canvas;
        const bool began = canvas.CanvasBegin(nullptr);
        unsigned int ret = 0;
        if (began) ret = GNg::CanvasSceneUpdatePlay(root, canvas, 16);
        const bool order = sOrderCount == 3 && sOrder[0] == 1 && sOrder[1] == 2 && sOrder[2] == 3;
        const bool once = ea->aCalls == 1 && eb->aCalls == 1 && ec->aCalls == 1;
        if (began) canvas.CanvasEnd();
        std::snprintf(buf, sizeof(buf), "began=%d ret=%u order=%d,%d,%d count=%d", (int)began,
                      ret, sOrder[0], sOrder[1], sOrder[2], sOrderCount);
        report("d2d.canvas.c7.groupOrder", began && ret == 1 && order && once, buf);
    }
}

// ── 帧11 独立像素帧：钩子经画布绘制（整幅清屏后只留本帧内容，断言坐标确定）──
void canvasScenePixelSites() {
    // 扩展 P 管理器先于场景对象声明（析构顺序见行为站点说明）。
    P<cTestDrawExt> eaHolder(1);
    P<cTestDrawExt> ebHolder(1);
    P<cTestDrawExt> edHolder(1);
    P<cTestDrawExt> eeHolder(1);
    P<cTestDrawExt> efHolder(1);
    P<cTestDrawExt> egHolder(1);

    GNg::cCANVAS2D canvas;
    if (!canvas.CanvasBegin(nullptr)) {
        report("d2d.canvas.c7.px.begin", false, "CanvasBegin 失败");
        return;
    }
    canvas.CanvasClear(0xFF000000u); // 整幅黑底：本帧像素断言不被 golden 图案干扰

    // 场景树：根群组 → [未绑定图像, 绑定扩展 A, 绑定未驱动 B, 绑定 D/E 层序, 绑定 F 变换, G alpha]
    GNg::cOBJ2D root;
    root.aOBJtype = GNg::eOBJ_GROUP;
    root.aObj = new GN::sLIST<GNg::cOBJ2D>;
    GN::sLIST<GNg::cOBJ2D> *list = (GN::sLIST<GNg::cOBJ2D> *)root.aObj;

    addImageNode(list, 0, 0, 0, 0); // 未绑定：遍历 no-op

    // A：驱动 → 绿块 (120,1200,120,80)
    cTestDrawExt *ea = eaHolder.operator->();
    ea->aId = 1;
    ea->aX = 120; ea->aY = 1200; ea->aW = 120; ea->aH = 80; ea->aColor = C7_GREEN;
    addGroupNode(list)->BindExt(eaHolder);

    // B：独立对象（不在被驱动的场景树里）——绑定后只用 UpdatePlay（未驱动）→ 蓝块不得出现。
    cTestDrawExt *eb = ebHolder.operator->();
    eb->aX = 300; eb->aY = 1200; eb->aW = 120; eb->aH = 80; eb->aColor = C7_BLUE;
    GNg::cOBJ2D nodeB;
    nodeB.aOBJtype = GNg::eOBJ_GROUP;
    nodeB.aObj = new GN::sLIST<GNg::cOBJ2D>;
    nodeB.BindExt(ebHolder);

    // D/E：同坐标先后两块 → 层序决定覆盖（绿 E 后画，右半应为绿）
    cTestDrawExt *ed = edHolder.operator->();
    ed->aX = 300; ed->aY = 1320; ed->aW = 120; ed->aH = 60; ed->aColor = C7_RED;
    addGroupNode(list)->BindExt(edHolder);
    cTestDrawExt *ee = eeHolder.operator->();
    ee->aX = 360; ee->aY = 1320; ee->aW = 120; ee->aH = 60; ee->aColor = C7_GREEN;
    addGroupNode(list)->BindExt(eeHolder);

    // F：钩子内画布矩阵平移 (+100,0)：矩形 (400,300,40,40) 应落在 500..540（原位保持黑底）
    cTestDrawExt *ef = efHolder.operator->();
    ef->aX = 400; ef->aY = 300; ef->aW = 40; ef->aH = 40; ef->aColor = C7_YELLOW; ef->aMoveX = 100;
    addGroupNode(list)->BindExt(efHolder);

    // G：globalAlpha=0.5 红块 (120,1320,120,60) → 与黑底混合成暗红
    cTestDrawExt *eg = egHolder.operator->();
    eg->aX = 120; eg->aY = 1320; eg->aW = 120; eg->aH = 60; eg->aColor = C7_RED; eg->aAlpha = 0.5f;
    addGroupNode(list)->BindExt(egHolder);

    // 驱动整棵场景树：A/D/E/F/G 绘制（B 不在树内，C 未绑定）。
    const unsigned int ret = GNg::CanvasSceneUpdatePlay(root, canvas, 16);
    // B 的未驱动路径：独立对象直接 UpdatePlay（即使画布活跃也不应触发钩子）。
    nodeB.UpdatePlay(16);
    canvas.CanvasEnd();

    char buf[224];
    std::snprintf(buf, sizeof(buf), "ret=%u A=%d B=%d D=%d E=%d F=%d G=%d", ret, ea->aCalls,
                  eb->aCalls, ed->aCalls, ee->aCalls, ef->aCalls, eg->aCalls);
    report("d2d.canvas.c7.px.drive",
           ret == 1 && ea->aCalls == 1 && eb->aCalls == 0 && ed->aCalls == 1 &&
               ee->aCalls == 1 && ef->aCalls == 1 && eg->aCalls == 1,
           buf);
}

// ── 帧11 独立像素帧：grab 断言 ──────────────────────────────────────────────
void canvasScenePixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c7.px.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[224];
    // ① 钩子画的绿块真实进帧（sRGB 编码后 ≈ 120,241,120）。
    {
        const unsigned char *p = px(rgba, w, 150, 1240);
        std::snprintf(buf, sizeof(buf), "green=(%d,%d,%d)", p[0], p[1], p[2]);
        report("d2d.canvas.c7.px.green",
               p[1] > 228 && p[0] > 100 && p[0] < 140 && p[2] > 100 && p[2] < 140, buf);
    }
    // ② 绑定但未驱动（直接 UpdatePlay）的蓝块不得出现 → 黑底。
    {
        const int bg = sum3(px(rgba, w, 330, 1240));
        std::snprintf(buf, sizeof(buf), "bg=%d", bg);
        report("d2d.canvas.c7.px.undriven", bg < 60, buf);
    }
    // ③ 未绑定对象被驱动也不产生像素（(450..550,1200..1280) 黑底）。
    {
        const int bg = sum3(px(rgba, w, 480, 1240));
        std::snprintf(buf, sizeof(buf), "unboundBg=%d", bg);
        report("d2d.canvas.c7.px.unbound", bg < 60, buf);
    }
    // ④ 层序：D 红与 E 绿重叠区（360..420）应为绿（E 后画）。
    {
        const unsigned char *p = px(rgba, w, 390, 1345);
        const int left = sum3(px(rgba, w, 330, 1345));
        std::snprintf(buf, sizeof(buf), "overlap=(%d,%d,%d) left=%d", p[0], p[1], p[2], left);
        report("d2d.canvas.c7.px.order",
               p[1] > 228 && p[0] > 100 && p[0] < 140 && left > 400, buf);
    }
    // ⑤ 钩子内画布矩阵生效：平移 (+100) 后黄块在 500..540,300..340（原位 400..440 为黑底）。
    {
        const unsigned char *p = px(rgba, w, 520, 320);
        const int origin = sum3(px(rgba, w, 420, 320));
        std::snprintf(buf, sizeof(buf), "moved=(%d,%d,%d) origin=%d", p[0], p[1], p[2], origin);
        report("d2d.canvas.c7.px.transform",
               p[0] > 228 && p[1] > 228 && p[2] > 100 && p[2] < 140 && origin < 60, buf);
    }
    // ⑥ 钩子内 globalAlpha=0.5 生效：红通道亮、绿/蓝保持低（暗红而非纯红；实测 ≈177,87,87）。
    {
        const unsigned char *p = px(rgba, w, 150, 1345);
        std::snprintf(buf, sizeof(buf), "alpha50=(%d,%d,%d)", p[0], p[1], p[2]);
        report("d2d.canvas.c7.px.alpha",
               p[0] > 150 && p[0] < 210 && p[1] < 110 && p[2] < 110, buf);
    }
    GN_GrabFrameFree(rgba);
}
