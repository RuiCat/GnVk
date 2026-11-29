// pmxSoftBodySim.cpp — PMX 软体 → 通用 XPBD 软体（P1.10）。
#include <GN.h>
#include "pmxSoftBodySim.h"

#include <vector>

namespace mmd {

bool buildSoftBodyFromPmx(const PmxModel &model, uint32_t softBodyIndex, GN3d::cSOFTBODY &out) {
    if(softBodyIndex >= model.softBodies.size()) return false;
    const PmxSoftBody &sb = model.softBodies[softBodyIndex];
    if(model.vertices.empty() || model.indices.size() < 3) return false;

    // targetMaterial 对应材质的索引段（PMX 索引按材质顺序分组）。
    size_t begin = 0, end = model.indices.size();
    if(sb.targetMaterial >= 0 && (size_t)sb.targetMaterial < model.materials.size()) {
        size_t offset = 0;
        for(size_t m = 0; m < model.materials.size(); ++m) {
            const size_t count = (size_t)(model.materials[m].indexCount > 0
                                              ? model.materials[m].indexCount
                                              : 0);
            if((int32_t)m == sb.targetMaterial) {
                begin = offset;
                end = offset + count;
                break;
            }
            offset += count;
        }
        if(end > model.indices.size()) end = model.indices.size();
        if(begin >= end) return false;
    }

    // 顶点位置（模型整体顶点表；索引段引用其中顶点）。
    std::vector<GNg::sVEC3> positions(model.vertices.size());
    for(size_t i = 0; i < model.vertices.size(); ++i) {
        positions[i] = GNg::sVEC3{model.vertices[i].position[0],
                                  model.vertices[i].position[1],
                                  model.vertices[i].position[2]};
    }
    std::vector<uint32_t> indices(model.indices.begin() + (long)begin,
                                  model.indices.begin() + (long)end);

    GN3d::sSOFTBODY_DESC desc;
    if(sb.mass > 0.0f) desc.aMass = sb.mass;
    if(!out.create(positions.data(), (uint32_t)positions.size(), indices.data(),
                   (uint32_t)indices.size(), desc))
        return false;

    // 固定点：pinVertices + anchors 的 relatedVertex。
    for(size_t i = 0; i < sb.pinVertices.size(); ++i) {
        const int32_t v = sb.pinVertices[i];
        if(v >= 0) out.pinVertex((uint32_t)v);
    }
    for(size_t i = 0; i < sb.anchors.size(); ++i) {
        const int32_t v = sb.anchors[i].relatedVertex;
        if(v >= 0) out.pinVertex((uint32_t)v);
    }
    return true;
}

} // namespace mmd