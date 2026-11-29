// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 3D 模型系统 实现                              ║
// ║  OBJ 加载器 + 几何体生成器                                ║
// ╚══════════════════════════════════════════════════════════╝
#include <GN.h>
#include "GN_3Dmodel.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include <vector>
#include <string>

#ifdef GN_USING_3D
#include "_Vulkan/GN_Vk.h"
#include "_Vulkan/vkLayerPbr.h"
#endif

namespace GN3d {

using namespace GNg;

// ═══════════════════════════════════════════════════════════
//  sMESH_LOD 实现（P10：烘焙级的 CPU 数据，PBR 路径每次绘制动态上传）
// ═══════════════════════════════════════════════════════════
sMESH_LOD::sMESH_LOD()
    : aVertices(0), aIndices(0), aVertexCount(0), aIndexCount(0), aMaxError(0.0f) {}

sMESH_LOD::~sMESH_LOD() {
    delete[] aVertices;
    delete[] aIndices;
    aVertices = 0;
    aIndices = 0;
    aVertexCount = 0;
    aIndexCount = 0;
}

// ═══════════════════════════════════════════════════════════
//  sMESH 实现
// ═══════════════════════════════════════════════════════════
sMESH::sMESH() : aVertices(0), aIndices(0), aVertexCount(0), aIndexCount(0),
                 aLods(0), aLodCount(0), aBoundRadius(0.0f), aVisible(true)
#ifdef GN_USING_3D
                 ,
                 aVertexBuffer(VK_NULL_HANDLE), aVertexMemory(VK_NULL_HANDLE), aIndexBuffer(VK_NULL_HANDLE), aIndexMemory(VK_NULL_HANDLE)
#endif
{
    aName[0] = 0;
    aDiffuse[0] = 0.8f;
    aDiffuse[1] = 0.8f;
    aDiffuse[2] = 0.8f;
    aSpecular[0] = 1.0f;
    aSpecular[1] = 1.0f;
    aSpecular[2] = 1.0f;
    aShininess = 32.0f;
    aMaterial = 0;
    aAlbedoTex = nullptr;
    aNormalTex = nullptr;
}

sMESH::~sMESH() {
    Release();
    ReleaseGPU();
}

void sMESH::Release() {
    if(aVertices) {
        delete[] aVertices;
        aVertices = 0;
    }
    if(aIndices) {
        delete[] aIndices;
        aIndices = 0;
    }
    if(aLods) {
        delete[] aLods; // sMESH_LOD 的析构负责各级数组
        aLods = 0;
    }
    aLodCount = 0;
    aBoundRadius = 0.0f;
    aVertexCount = 0;
    aIndexCount = 0;
}

void sMESH::ReleaseGPU() {
#ifdef GN_USING_3D
    GNg::GN_VkRelease3DMesh(aVertexBuffer, aVertexMemory, aIndexBuffer, aIndexMemory);
    aVertexBuffer = VK_NULL_HANDLE;
    aVertexMemory = VK_NULL_HANDLE;
    aIndexBuffer = VK_NULL_HANDLE;
    aIndexMemory = VK_NULL_HANDLE;
#endif
}

void sMESH::UploadToGPU() {
#ifdef GN_USING_3D
    GNg::GN_VkUpload3DMesh(&aVertexBuffer, &aVertexMemory,
                           &aIndexBuffer, &aIndexMemory,
                           aVertices, aVertexCount, sizeof(VkVertex3D),
                           aIndices, aIndexCount);
#endif
}

void sMESH::Draw(const sMAT44 *modelMatrix) const {
    if(!aVisible) return;
#ifdef GN_USING_3D
    float sr = 1.0f, sg = 1.0f, sb = 1.0f, sh = 32.0f;
    const GNg::sIMAGE *tex = aAlbedoTex; // 优先 mesh 纹理
    if(aMaterial) {
        sr = aMaterial->aSpecular.x;
        sg = aMaterial->aSpecular.y;
        sb = aMaterial->aSpecular.z;
        sh = aMaterial->aShininess;
        if(!tex) tex = aMaterial->aAlbedoTex; // 从材质获取纹理
    } else {
        sr = aSpecular[0];
        sg = aSpecular[1];
        sb = aSpecular[2];
        sh = aShininess;
    }
    GNg::GN_VkDraw3D(aVertices, aVertexCount,
                     aIndices, aIndexCount,
                     modelMatrix,
                     aDiffuse[0], aDiffuse[1], aDiffuse[2],
                     sr, sg, sb, sh, tex);
#else
    (void)modelMatrix;
#endif
}

void sMESH::DrawPBR(const sMAT44 *modelMatrix) const { DrawPBRLevel(modelMatrix, 0); }

void sMESH::DrawPBRLevel(const sMAT44 *modelMatrix, uint32_t level, bool forceBlend) const {
    if(!aVisible) return;
#ifdef GN_USING_3D
    float dr = 0.8f, dg = 0.8f, db = 0.8f, rough = 0.5f, metal = 0.0f, ao = 1.0f;
    float alphaCutoff = 0.0f; // 0 = 不裁
    // 自发光：颜色 × 强度。默认 0 = 不发光（与加入本字段之前的画面逐位一致）。
    float emissiveR = 0.0f, emissiveG = 0.0f, emissiveB = 0.0f, emissiveIntensity = 0.0f;
    float opacity = 1.0f; // BLEND 玻璃不透明度
    bool blend = forceBlend; // 排序绘制的第二趟可强制走混合管线
    const GNg::sIMAGE *albTex = aAlbedoTex;
    const GNg::sIMAGE *nrmTex = aNormalTex;
    if(aMaterial) {
        dr = aMaterial->aDiffuse.x;
        dg = aMaterial->aDiffuse.y;
        db = aMaterial->aDiffuse.z;
        rough = aMaterial->aRoughness;
        metal = aMaterial->aMetallic;
        // 只有 MASK 做 alpha test；BLEND 交给混合管线（cutoff 传 0），OPAQUE 不裁。
        if(aMaterial->aAlphaMode == eALPHA_MASK) alphaCutoff = aMaterial->aAlphaCutoff;
        if(aMaterial->aAlphaMode == eALPHA_BLEND) blend = true;
        if(!albTex) albTex = aMaterial->aAlbedoTex;
        if(!nrmTex) nrmTex = aMaterial->aNormalTex;
        emissiveR = aMaterial->aEmissive.x;
        emissiveG = aMaterial->aEmissive.y;
        emissiveB = aMaterial->aEmissive.z;
        emissiveIntensity = aMaterial->aEmissiveIntensity;
        opacity = aMaterial->aOpacity;
    } else {
        dr = aDiffuse[0];
        dg = aDiffuse[1];
        db = aDiffuse[2];
    }
    // 选级：越界/该级无数据时退回 LOD0（aVertices/aIndices），保证单级路径逐位一致。
    const float *vertices = aVertices;
    const uint32_t *indices = aIndices;
    uint32_t vertexCount = aVertexCount;
    uint32_t indexCount = aIndexCount;
    if(aLods && level < aLodCount) {
        const sMESH_LOD &lod = aLods[level];
        if(lod.aVertices && lod.aVertexCount > 0) {
            vertices = lod.aVertices;
            indices = lod.aIndices;
            vertexCount = lod.aVertexCount;
            indexCount = lod.aIndexCount;
        }
    }
    // Phase B：feature flag 选 canonical（GN_VkLayerDrawPBRPass）或 legacy（GN_VkDraw3DPBR）。
    if(GNg::GN_Vk.useCanonicalPbr) {
        GN3d::sMATERIAL_UBO mat;
        std::memset(&mat, 0, sizeof(mat));
        mat.aAlbedo[0] = dr;
        mat.aAlbedo[1] = dg;
        mat.aAlbedo[2] = db;
        mat.aAlbedo[3] = alphaCutoff;
        mat.aPbr[0] = rough;
        mat.aPbr[1] = metal;
        mat.aPbr[2] = ao;
        mat.aPbr[3] = opacity;
        mat.aEmissive[0] = emissiveR;
        mat.aEmissive[1] = emissiveG;
        mat.aEmissive[2] = emissiveB;
        mat.aEmissive[3] = emissiveIntensity;
        GNg::GN_VkLayerDrawPBRPass(*modelMatrix, mat, albTex, nrmTex, blend, vertices, vertexCount,
                                   indices, indexCount);
        return;
    }
    GNg::GN_VkDraw3DPBR(vertices, vertexCount,
                        indices, indexCount,
                        modelMatrix,
                        dr, dg, db,
                        rough, metal, ao,
                        albTex, nrmTex,
                        alphaCutoff, blend,
                        emissiveR, emissiveG, emissiveB, emissiveIntensity, opacity);
#else
    (void)modelMatrix;
    (void)level;
    (void)forceBlend;
#endif
}

// L3：阴影深度绘制。顶点与 PBR 同格式（VkVertex3D，11 floats），由 GN_VkShadowDraw 上传。
void sMESH::DrawShadow(const sMAT44 *modelMatrix) const {
    if(!aVisible) return;
#ifdef GN_USING_3D
    if(!aVertices || aVertexCount == 0 || !modelMatrix) return;
    GNg::GN_VkShadowDraw(aVertices, aVertexCount, aIndices, aIndexCount, modelMatrix);
#else
    (void)modelMatrix;
#endif
}

namespace {

// 网格是否走透明混合：只看材质 alpha 模式（无材质 = 不透明）。
bool isBlendMesh(const sMESH &mesh) {
    return mesh.aMaterial != 0 && mesh.aMaterial->aAlphaMode == eALPHA_BLEND;
}

// 网格世界 AABB 中心：顶点（11 floats/顶点，位置在前 3 个）求局部 AABB，中心经模型矩阵变换。
// 仿射变换下盒体中心 = 局部中心变换结果，无需变换 8 个角。无顶点返回 false。
bool meshWorldCenter(const sMESH &mesh, const sMAT44 &transform, sVEC3 &out) {
    if(mesh.aVertices == 0 || mesh.aVertexCount == 0) return false;
    float minX = mesh.aVertices[0], maxX = mesh.aVertices[0];
    float minY = mesh.aVertices[1], maxY = mesh.aVertices[1];
    float minZ = mesh.aVertices[2], maxZ = mesh.aVertices[2];
    for(uint32_t i = 1; i < mesh.aVertexCount; ++i) {
        const float *v = mesh.aVertices + (size_t)i * 11u;
        if(v[0] < minX) minX = v[0];
        if(v[0] > maxX) maxX = v[0];
        if(v[1] < minY) minY = v[1];
        if(v[1] > maxY) maxY = v[1];
        if(v[2] < minZ) minZ = v[2];
        if(v[2] > maxZ) maxZ = v[2];
    }
    const sVEC3 localCenter = {(minX + maxX) * 0.5f, (minY + maxY) * 0.5f, (minZ + maxZ) * 0.5f};
    Mat44TransformCoord(&out, &localCenter, &transform);
    return true;
}

} // namespace

// ═══════════════════════════════════════════════════════════
//  cMODEL 实现
// ═══════════════════════════════════════════════════════════
cMODEL::cMODEL()
    : aMeshes(0), aMeshCount(0), aMaterials(0), aMaterialCount(0), aVisible(true),
      aWorldAABBValid(false), aAABBMeshCount(0) {
    aName[0] = 0;
    Mat44Identity(&aTransform);
    Mat44Identity(&aAABBTransform);
    aPosition.x = aPosition.y = aPosition.z = 0.0f;
    QuatIdentity(&aRotation);
    aScale.x = aScale.y = aScale.z = 1.0f;
}

cMODEL::~cMODEL() {
    Release();
    ReleaseGPU();
}

void cMODEL::Release() {
    if(aMeshes) {
        for(uint32_t i = 0; i < aMeshCount; ++i) aMeshes[i].Release();
        delete[] aMeshes;
        aMeshes = 0;
    }
    aMeshCount = 0;
    // 材质池必须在网格之后释放：网格的 aMaterial 只是指向池内的裸指针。
    if(aMaterials) {
        delete[] aMaterials;
        aMaterials = 0;
    }
    aMaterialCount = 0;
}

void cMODEL::ReleaseGPU() {
    if(aMeshes) {
        for(uint32_t i = 0; i < aMeshCount; ++i) aMeshes[i].ReleaseGPU();
    }
}

void cMODEL::UploadAllToGPU() {
    if(aMeshes) {
        for(uint32_t i = 0; i < aMeshCount; ++i) aMeshes[i].UploadToGPU();
    }
}

void cMODEL::UpdateTransform() {
    Mat44ComposeTRS(&aTransform, &aPosition, &aRotation, &aScale);
}

void cMODEL::Draw() const {
    if(!aVisible || !aMeshes) return;
    for(uint32_t i = 0; i < aMeshCount; ++i) {
        aMeshes[i].Draw(&aTransform);
    }
}

void cMODEL::DrawPBR() const { DrawPBRWithLod(0, 0); }

void cMODEL::DrawPBRWithLod(const uint32_t *levels, uint32_t levelCount) const {
    if(!aVisible || !aMeshes) return;
    for(uint32_t i = 0; i < aMeshCount; ++i) {
        const uint32_t level = (levels && i < levelCount) ? levels[i] : 0u;
        aMeshes[i].DrawPBRLevel(&aTransform, level);
    }
}

// L3：阴影投影只画 OPAQUE 网格（阴影管线无片元 alpha test，MASK/BLEND 会投出整片硬影）。
void cMODEL::DrawShadow() const {
    if(!aVisible || !aMeshes) return;
    for(uint32_t i = 0; i < aMeshCount; ++i) {
        const sMESH &mesh = aMeshes[i];
        if(mesh.aMaterial && mesh.aMaterial->aAlphaMode != eALPHA_OPAQUE) continue;
        mesh.DrawShadow(&aTransform);
    }
}

void cMODEL::DrawPBRSorted(const GNg::sVEC3 &cameraPos) const {
    if(!aVisible || !aMeshes) return;
    // 第一趟：OPAQUE / MASK 保持原顺序（不排序不影响遮挡正确性）。
    for(uint32_t i = 0; i < aMeshCount; ++i) {
        if(!isBlendMesh(aMeshes[i])) aMeshes[i].DrawPBRLevel(&aTransform, 0);
    }
    // 第二趟：BLEND 按网格世界 AABB 中心到相机的距离由远到近（仅网格级排序；
    // 网格内部不做逐三角形排序，交织几何仍可能出现混合顺序误差）。
    struct sBlendEntry {
        uint32_t aIndex;
        float aDistanceSqr;
    };
    std::vector<sBlendEntry> entries;
    entries.reserve(aMeshCount);
    for(uint32_t i = 0; i < aMeshCount; ++i) {
        if(!isBlendMesh(aMeshes[i])) continue;
        sBlendEntry entry;
        entry.aIndex = i;
        entry.aDistanceSqr = 0.0f;
        sVEC3 center;
        if(meshWorldCenter(aMeshes[i], aTransform, center)) {
            const float dx = center.x - cameraPos.x;
            const float dy = center.y - cameraPos.y;
            const float dz = center.z - cameraPos.z;
            entry.aDistanceSqr = dx * dx + dy * dy + dz * dz;
        }
        entries.push_back(entry);
    }
    std::stable_sort(entries.begin(), entries.end(),
                     [](const sBlendEntry &a, const sBlendEntry &b) {
                         return a.aDistanceSqr > b.aDistanceSqr; // 远 → 近
                     });
    for(size_t i = 0; i < entries.size(); ++i) {
        aMeshes[entries[i].aIndex].DrawPBRLevel(&aTransform, 0, true);
    }
}

// ═══════════════════════════════════════════════════════════
//  OBJ 加载器
// ═══════════════════════════════════════════════════════════

struct ObjIndex {
    int v, vt, vn;
};

struct ObjFace {
    ObjIndex a, b, c;
};

bool cMODEL::LoadOBJ(const char *filename) {
    FILE *fp = fopen(filename, "rb");
    if(!fp) return false;

    const char *slash = strrchr(filename, '/');
    const char *bslash = strrchr(filename, '\\');
    const char *fn = slash ? slash + 1 : (bslash ? bslash + 1 : filename);
    strncpy(aName, fn, sizeof(aName) - 1);
    aName[sizeof(aName) - 1] = 0;

    std::vector<float> positions;
    std::vector<float> normals;
    std::vector<float> texcoords;
    std::vector<ObjFace> faces;
    std::vector<uint32_t> faceGroups;
    std::vector<std::string> groupNames;
    uint32_t currentGroup = 0;
    groupNames.push_back("default");

    char line[512];
    while(fgets(line, sizeof(line), fp)) {
        if(line[0] == '\n' || line[0] == '\r' || line[0] == '#') continue;

        if(strncmp(line, "v ", 2) == 0) {
            float x, y, z;
            if(sscanf(line + 2, "%f %f %f", &x, &y, &z) == 3) {
                positions.push_back(x);
                positions.push_back(y);
                positions.push_back(z);
            }
        } else if(strncmp(line, "vn ", 3) == 0) {
            float x, y, z;
            if(sscanf(line + 3, "%f %f %f", &x, &y, &z) == 3) {
                normals.push_back(x);
                normals.push_back(y);
                normals.push_back(z);
            }
        } else if(strncmp(line, "vt ", 3) == 0) {
            float u, v = 0;
            if(sscanf(line + 3, "%f %f", &u, &v) >= 1) {
                texcoords.push_back(u);
                // OBJ 的 v 原点在左下，而图像/UV 统一为左上原点 + v 向下 ⇒ 导入时翻转。
                texcoords.push_back(GN3d::flipTextureV(v));
            }
        } else if(strncmp(line, "f ", 2) == 0) {
            ObjFace f;
            int n = 0;
            char *tok = line + 2;
            while(*tok && n < 3) {
                while(*tok == ' ') ++tok;
                int v = 0, vt = 0, vn = 0;
                if(sscanf(tok, "%d/%d/%d", &v, &vt, &vn) >= 1) {
                    if(n == 0) {
                        f.a.v = v;
                        f.a.vt = vt;
                        f.a.vn = vn;
                    } else if(n == 1) {
                        f.b.v = v;
                        f.b.vt = vt;
                        f.b.vn = vn;
                    } else {
                        f.c.v = v;
                        f.c.vt = vt;
                        f.c.vn = vn;
                    }
                    ++n;
                }
                while(*tok && *tok != ' ') ++tok;
            }
            if(n >= 3) {
                faces.push_back(f);
                faceGroups.push_back(currentGroup);
            }
        } else if(strncmp(line, "usemtl ", 7) == 0 || strncmp(line, "g ", 2) == 0) {
            const char *name = (line[0] == 'u') ? line + 7 : line + 2;
            char gname[128];
            strncpy(gname, name, sizeof(gname) - 1);
            gname[sizeof(gname) - 1] = 0;
            char *nl = strchr(gname, '\n');
            if(nl) *nl = 0;
            nl = strchr(gname, '\r');
            if(nl) *nl = 0;
            char *s = gname;
            while(*s == ' ') ++s;

            bool found = false;
            for(uint32_t gi = 0; gi < (uint32_t)groupNames.size(); ++gi) {
                if(groupNames[gi] == s) {
                    currentGroup = gi;
                    found = true;
                    break;
                }
            }
            if(!found) {
                currentGroup = (uint32_t)groupNames.size();
                groupNames.push_back(s);
            }
        }
    }
    fclose(fp);

    if(faces.empty() || positions.empty()) { return false; }

    // 自动计算法线
    if(normals.empty()) {
        normals.resize(positions.size(), 0.0f);
        for(size_t fi = 0; fi < faces.size(); ++fi) {
            int i0 = (faces[fi].a.v - 1) * 3, i1 = (faces[fi].b.v - 1) * 3, i2 = (faces[fi].c.v - 1) * 3;
            if(i0 < 0 || i1 < 0 || i2 < 0 || (size_t)i2 + 2 >= positions.size()) continue;
            float ax = positions[i1 + 0] - positions[i0 + 0];
            float ay = positions[i1 + 1] - positions[i0 + 1];
            float az = positions[i1 + 2] - positions[i0 + 2];
            float bx = positions[i2 + 0] - positions[i0 + 0];
            float by = positions[i2 + 1] - positions[i0 + 1];
            float bz = positions[i2 + 2] - positions[i0 + 2];
            float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
            for(int j = 0; j < 3; j++) {
                int idx = (j == 0 ? faces[fi].a.v : (j == 1 ? faces[fi].b.v : faces[fi].c.v)) - 1;
                if((size_t)(idx * 3 + 2) < normals.size()) {
                    normals[idx * 3 + 0] += nx;
                    normals[idx * 3 + 1] += ny;
                    normals[idx * 3 + 2] += nz;
                }
            }
        }
        for(size_t i = 0; i + 2 < normals.size(); i += 3) {
            float len = sqrtf(normals[i] * normals[i] + normals[i + 1] * normals[i + 1] + normals[i + 2] * normals[i + 2]);
            if(len > 0.00001f) {
                normals[i] /= len;
                normals[i + 1] /= len;
                normals[i + 2] /= len;
            }
        }
    }

    if(texcoords.empty()) {
        texcoords.push_back(0.0f);
        texcoords.push_back(0.0f);
    }

    uint32_t groupCount = (uint32_t)groupNames.size();
    aMeshCount = groupCount;
    aMeshes = new sMESH[groupCount];

    for(uint32_t gi = 0; gi < groupCount; ++gi) {
        strncpy(aMeshes[gi].aName, groupNames[gi].c_str(), sizeof(aMeshes[gi].aName) - 1);

        std::vector<ObjFace> gf;
        for(size_t fi = 0; fi < faces.size(); ++fi) {
            if(faceGroups[fi] == gi) gf.push_back(faces[fi]);
        }
        if(gf.empty()) {
            aMeshes[gi].aVertices = 0;
            aMeshes[gi].aIndices = 0;
            aMeshes[gi].aVertexCount = 0;
            aMeshes[gi].aIndexCount = 0;
            continue;
        }

        uint32_t triCount = (uint32_t)gf.size();
        aMeshes[gi].aVertexCount = triCount * 3;
        aMeshes[gi].aIndexCount = triCount * 3;
        aMeshes[gi].aVertices = new float[aMeshes[gi].aVertexCount * 11];
        aMeshes[gi].aIndices = new uint32_t[aMeshes[gi].aIndexCount];

        float *vtx = aMeshes[gi].aVertices;
        for(uint32_t ti = 0; ti < triCount; ++ti) {
            ObjIndex idxs[3] = {gf[ti].a, gf[ti].b, gf[ti].c};
            for(int v = 0; v < 3; ++v) {
                int pi = idxs[v].v - 1;
                int ni = idxs[v].vn - 1;
                int ti_idx = idxs[v].vt - 1;

                if(pi >= 0 && (size_t)(pi * 3 + 2) < positions.size()) {
                    vtx[0] = positions[pi * 3 + 0];
                    vtx[1] = positions[pi * 3 + 1];
                    vtx[2] = positions[pi * 3 + 2];
                } else {
                    vtx[0] = vtx[1] = vtx[2] = 0.0f;
                }

                if(ni >= 0 && (size_t)(ni * 3 + 2) < normals.size()) {
                    vtx[3] = normals[ni * 3 + 0];
                    vtx[4] = normals[ni * 3 + 1];
                    vtx[5] = normals[ni * 3 + 2];
                } else if(pi >= 0 && (size_t)(pi * 3 + 2) < normals.size()) {
                    vtx[3] = normals[pi * 3 + 0];
                    vtx[4] = normals[pi * 3 + 1];
                    vtx[5] = normals[pi * 3 + 2];
                } else {
                    vtx[3] = vtx[4] = 0.0f;
                    vtx[5] = 1.0f;
                }

                vtx[6] = 1.0f;
                vtx[7] = 0.0f;
                vtx[8] = 0.0f;

                if(ti_idx >= 0 && (size_t)(ti_idx * 2 + 1) < texcoords.size()) {
                    vtx[9] = texcoords[ti_idx * 2 + 0];
                    vtx[10] = texcoords[ti_idx * 2 + 1];
                } else {
                    vtx[9] = 0.0f;
                    vtx[10] = 0.0f;
                }

                vtx += 11;
                aMeshes[gi].aIndices[ti * 3 + v] = ti * 3 + v;
            }
        }
    }

    UpdateTransform();
    return true;
}

// ═══════════════════════════════════════════════════════════
//  几何体生成器
// ═══════════════════════════════════════════════════════════
cMODEL *CreateCubeModel(float size, float r, float g, float b) {
    cMODEL *m = new cMODEL();
    memcpy(m->aName, "Cube", sizeof("Cube"));
    float h = size * 0.5f;

    m->aMeshCount = 1;
    m->aMeshes = new sMESH[1];
    // 6 面 × 4 顶点 = **24** 个顶点、36 个索引（每面 2 个三角形）。
    // 这里曾经写成 36 —— 顶点数组因此有 12 个**未初始化**顶点，而 computeWorldAABB
    // 会把它们算进包围盒，得到 ±1e15 量级的垃圾盒（P6 做场景剔除时被抓住）。
    // 任何依赖 AABB 的逻辑（剔除/排序/LOD/阴影拟合）都会因此失效。
    m->aMeshes[0].aVertexCount = 24;
    m->aMeshes[0].aIndexCount = 36;
    m->aMeshes[0].aDiffuse[0] = r;
    m->aMeshes[0].aDiffuse[1] = g;
    m->aMeshes[0].aDiffuse[2] = b;

    float *v = new float[24 * 11];
    uint32_t *idx = new uint32_t[36];
    for(int i = 0; i < 36; i++) idx[i] = i; // setFace 会逐面覆盖

    auto setFace = [&](int fi, float nx, float ny, float nz,
                       float x0, float y0, float z0, float x1, float y1, float z1,
                       float x2, float y2, float z2, float x3, float y3, float z3) {
        int base = fi * 44; // 4 vertices * 11 floats
        auto sv = [&](int vi, float px, float py, float pz, float u, float uv) {
            int b_ofs = base + vi * 11; // B9-3: 避免阴影参数 b
            v[b_ofs + 0] = px;
            v[b_ofs + 1] = py;
            v[b_ofs + 2] = pz;
            v[b_ofs + 3] = nx;
            v[b_ofs + 4] = ny;
            v[b_ofs + 5] = nz;
            v[b_ofs + 6] = 1;
            v[b_ofs + 7] = 0;
            v[b_ofs + 8] = 0;
            v[b_ofs + 9] = u;
            v[b_ofs + 10] = uv;
        };
        sv(0, x0, y0, z0, 0, 0);
        sv(1, x1, y1, z1, 1, 0);
        sv(2, x2, y2, z2, 1, 1);
        sv(3, x3, y3, z3, 0, 1);
        int ib = fi * 6, vb = fi * 4;
        idx[ib + 0] = vb + 0;
        idx[ib + 1] = vb + 1;
        idx[ib + 2] = vb + 2; // CCW (配合 VK_FRONT_FACE_CLOCKWISE)
        idx[ib + 3] = vb + 0;
        idx[ib + 4] = vb + 2;
        idx[ib + 5] = vb + 3;
    };

    setFace(0, 1, 0, 0, h, -h, -h, h, h, -h, h, h, h, h, -h, h);
    setFace(1, -1, 0, 0, -h, -h, h, -h, h, h, -h, h, -h, -h, -h, -h);
    setFace(2, 0, 1, 0, -h, h, -h, -h, h, h, h, h, h, h, h, -h);
    setFace(3, 0, -1, 0, -h, -h, h, -h, -h, -h, h, -h, -h, h, -h, h);
    setFace(4, 0, 0, 1, -h, -h, h, h, -h, h, h, h, h, -h, h, h);
    setFace(5, 0, 0, -1, h, -h, -h, -h, -h, -h, -h, h, -h, h, h, -h);

    m->aMeshes[0].aVertices = v;
    m->aMeshes[0].aIndices = idx;
    memcpy(m->aMeshes[0].aName, "cube", sizeof("cube"));
    m->UpdateTransform();
    return m;
}

cMODEL *CreateSphereModel(float radius, int segments, float r, float g, float b) {
    cMODEL *m = new cMODEL();
    memcpy(m->aName, "Sphere", sizeof("Sphere"));
    m->aMeshCount = 1;
    m->aMeshes = new sMESH[1];
    m->aMeshes[0].aDiffuse[0] = r;
    m->aMeshes[0].aDiffuse[1] = g;
    m->aMeshes[0].aDiffuse[2] = b;

    int stacks = segments, slices = segments * 2;
    int vc = (stacks + 1) * (slices + 1), ic = stacks * slices * 6;

    float *v = new float[vc * 11];
    uint32_t *idx = new uint32_t[ic];

    for(int i = 0; i <= stacks; i++) {
        float phi = 3.14159265f * (float)i / (float)stacks;
        float y = -cosf(phi) * radius;
        float ringR = sinf(phi) * radius;
        for(int j = 0; j <= slices; j++) {
            float theta = 2.0f * 3.14159265f * (float)j / (float)slices;
            float x = cosf(theta) * ringR, z = sinf(theta) * ringR;
            int vi = (i * (slices + 1) + j) * 11;
            v[vi + 0] = x;
            v[vi + 1] = y;
            v[vi + 2] = z;
            float len = sqrtf(x * x + y * y + z * z);
            if(len > 0.0001f) {
                v[vi + 3] = x / len;
                v[vi + 4] = y / len;
                v[vi + 5] = z / len;
            } else {
                v[vi + 3] = 0;
                v[vi + 4] = 1;
                v[vi + 5] = 0;
            }
            v[vi + 6] = 1;
            v[vi + 7] = 0;
            v[vi + 8] = 0;
            v[vi + 9] = (float)j / (float)slices;
            v[vi + 10] = (float)i / (float)stacks;
        }
    }

    int ii = 0;
    for(int i = 0; i < stacks; i++) {
        for(int j = 0; j < slices; j++) {
            int a = i * (slices + 1) + j, b2 = a + slices + 1; // B9-3: b2 避免阴影参数 b
            idx[ii++] = a;
            idx[ii++] = b2;
            idx[ii++] = a + 1; // CCW
            idx[ii++] = a + 1;
            idx[ii++] = b2;
            idx[ii++] = b2 + 1;
        }
    }

    m->aMeshes[0].aVertices = v;
    m->aMeshes[0].aIndices = idx;
    m->aMeshes[0].aVertexCount = vc;
    m->aMeshes[0].aIndexCount = ic;
    memcpy(m->aMeshes[0].aName, "sphere", sizeof("sphere"));
    m->UpdateTransform();
    return m;
}

cMODEL *CreatePlaneModel(float width, float depth, float r, float g, float b) {
    cMODEL *m = new cMODEL();
    memcpy(m->aName, "Plane", sizeof("Plane"));
    m->aMeshCount = 1;
    m->aMeshes = new sMESH[1];
    m->aMeshes[0].aDiffuse[0] = r;
    m->aMeshes[0].aDiffuse[1] = g;
    m->aMeshes[0].aDiffuse[2] = b;

    float hw = width * 0.5f, hd = depth * 0.5f;
    float *v = new float[44]; // 4 verts * 11
    uint32_t *idx = new uint32_t[6];

    auto sv = [&](int vi, float x, float y, float z, float u, float uv) {
        v[vi + 0] = x;
        v[vi + 1] = y;
        v[vi + 2] = z;
        v[vi + 3] = 0;
        v[vi + 4] = 1;
        v[vi + 5] = 0;
        v[vi + 6] = 1;
        v[vi + 7] = 0;
        v[vi + 8] = 0;
        v[vi + 9] = u;
        v[vi + 10] = uv;
    };
    sv(0, -hw, 0, -hd, 0, 0);
    sv(11, hw, 0, -hd, 1, 0);
    sv(22, hw, 0, hd, 1, 1);
    sv(33, -hw, 0, hd, 0, 1);
    idx[0] = 0;
    idx[1] = 2;
    idx[2] = 1;
    idx[3] = 0;
    idx[4] = 3;
    idx[5] = 2; // CCW（法线 +Y；世界约定见 GN_Space.h）

    m->aMeshes[0].aVertices = v;
    m->aMeshes[0].aIndices = idx;
    m->aMeshes[0].aVertexCount = 4;
    m->aMeshes[0].aIndexCount = 6;
    memcpy(m->aMeshes[0].aName, "plane", sizeof("plane"));
    m->UpdateTransform();
    return m;
}

} // namespace GN3d
