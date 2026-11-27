#include <vulkan/vulkan.h>
#include <stdio.h>

bool bw_vk_init(VkInstance *inst, VkSurfaceKHR surface, VkDevice *dev, VkQueue *queue, uint32_t *qfam) {
    (void)inst; (void)surface; (void)dev; (void)queue; (void)qfam;
    return false;
}

void bw_vk_shutdown(VkInstance inst, VkDevice dev, VkSurfaceKHR surface) {
    (void)inst; (void)dev; (void)surface;
}