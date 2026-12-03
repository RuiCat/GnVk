// GN_2Dlayer.cpp — 2D 图层合成实现（2D_LIBRARY_PLAN P5）。
#include "GN_2Dlayer.h"
#include "GN_2Ddraw.h"
#include "GN_Format.h" // CR_RGBA

namespace GNg {

cLAYER2D::cLAYER2D() : aOpacity(1.0f), aBlend(1), aVisible(true), aX(0), aY(0) {}

bool cLAYER2D::Begin(int w, int h, int msaa) {
    if (w <= 0 || h <= 0) return false;
    if (!aTarget.vkImage || aTarget.width != w || aTarget.height != h) {
        aTarget.Release();
        aTarget.width = w; aTarget.height = h;
        aTarget.CreateEmptyToData(w, h, 1, CR_RGBA, 1, false, false);
    }
    if (!aTarget.vkImage) return false;
    aTarget.BeginRender(msaa, false, true);
    return true;
}

void cLAYER2D::End() { aTarget.EndRender(); }

bool cLAYER2D::Ready() const { return aTarget.vkImage != VK_NULL_HANDLE; }

void cLAYER2D::Draw() {
    if (!aVisible || !Ready()) return;
    float op = aOpacity < 0 ? 0 : (aOpacity > 1 ? 1 : aOpacity);
    unsigned int a = (unsigned int)(op * 255.0f + 0.5f) & 0xffu;
    unsigned int color = (a << 24) | 0x00FFFFFFu;
    ImageDraw(&aTarget, aX, aY, aTarget.width, aTarget.height, color, 0, aBlend);
}

void cLAYER2D_STACK::Add(cLAYER2D *layer) { if (layer) aLayers.push_back(layer); }
void cLAYER2D_STACK::Remove(cLAYER2D *layer) {
    for (size_t i = 0; i < aLayers.size(); ++i)
        if (aLayers[i] == layer) { aLayers.erase(aLayers.begin() + (long)i); return; }
}
bool cLAYER2D_STACK::MoveOrder(int from, int to) {
    if (from < 0 || to < 0 || from >= (int)aLayers.size() || to >= (int)aLayers.size()) return false;
    if (from == to) return true;
    cLAYER2D *l = aLayers[from];
    aLayers.erase(aLayers.begin() + from);
    aLayers.insert(aLayers.begin() + to, l);
    return true;
}
int cLAYER2D_STACK::Count() const { return (int)aLayers.size(); }
cLAYER2D *cLAYER2D_STACK::At(int i) { return (i >= 0 && i < (int)aLayers.size()) ? aLayers[i] : 0; }
void cLAYER2D_STACK::DrawComposite() {
    for (size_t i = 0; i < aLayers.size(); ++i) aLayers[i]->Draw();
}

} // namespace GNg
