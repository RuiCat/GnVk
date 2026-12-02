// vkImageUploadBinding.cpp — 持久上传缓存的引擎绑定层（V2 交叉层）。
// 核心在 modules/vkImageUpload.cpp（V1，设备/队列参数化）；本文件持有全局实例，
// 填 GN_Vk 句柄并保留 initialized 守卫。vkInternal.h 的旧声明与全部调用方不变。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkImageUpload.h"

namespace GNg {
namespace {
sImageUploader gUploader;
bool gUploaderReady = false;

bool ensureReady() {
    if (!GN_Vk.initialized) return false;
    if (!gUploaderReady) {
        imageUploaderInit(&gUploader, GN_Vk.device, GN_Vk.physicalDevice,
                          GN_Vk.graphicsQueue, GN_Vk.graphicsFamily);
        gUploaderReady = true;
    }
    return true;
}
} // namespace

unsigned char *BeginImageUpload(VkDeviceSize bytes) {
    if (!ensureReady()) return nullptr;
    return imageUploaderBegin(&gUploader, bytes);
}

bool EndImageUpload(VkImage image, uint32_t width, uint32_t height, int32_t offsetX,
                    int32_t offsetY, bool fromUndefined) {
    if (!ensureReady()) return false;
    return imageUploaderEnd(&gUploader, image, width, height, offsetX, offsetY, fromUndefined);
}

void DestroyImageUploadCache() {
    if (!gUploaderReady) return;
    imageUploaderDestroy(&gUploader);
    gUploaderReady = false;
}

} // namespace GNg
