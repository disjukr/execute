// Win32 WSI for the unkernel Vulkan driver. The ICD is its own loader.
#pragma once
struct kw_surface { HWND hwnd; };
#define SURF(s) ((struct kw_surface *)(uintptr_t)(s))
#define MAXIMG 8
struct kw_swapchain {
    struct kw_device *dev;
    struct kw_surface *surf;
    VkExtent2D extent;
    VkFormat format;
    VkPresentModeKHR mode;
    VkCompositeAlphaFlagBitsKHR alpha;
    uint32_t n, next;
    struct kw_image imgs[MAXIMG];
};

VkResult VKAPI_CALL kw_vkEnumerateInstanceLayerProperties(uint32_t *count, VkLayerProperties *props)
{
    *count = 0;
    return VK_SUCCESS;
}
VkResult VKAPI_CALL kw_vkCreateWin32SurfaceKHR(VkInstance inst, const VkWin32SurfaceCreateInfoKHR *ci,
        const VkAllocationCallbacks *alloc, VkSurfaceKHR *out)
{
    if (!ci || !IsWindow(ci->hwnd)) return VK_ERROR_SURFACE_LOST_KHR;
    struct kw_surface *s = malloc(sizeof(*s));
    if (!s) return VK_ERROR_OUT_OF_HOST_MEMORY;
    s->hwnd = ci->hwnd;
    *out = (VkSurfaceKHR)(uintptr_t)s;
    return VK_SUCCESS;
}
void VKAPI_CALL kw_vkDestroySurfaceKHR(VkInstance inst, VkSurfaceKHR s, const VkAllocationCallbacks *alloc)
{
    free(SURF(s));
}
VkBool32 VKAPI_CALL kw_vkGetPhysicalDeviceWin32PresentationSupportKHR(VkPhysicalDevice pd, uint32_t family)
{
    return !family;
}
VkResult VKAPI_CALL kw_vkGetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice pd, uint32_t family,
        VkSurfaceKHR s, VkBool32 *out)
{
    if (!s || !IsWindow(SURF(s)->hwnd)) return VK_ERROR_SURFACE_LOST_KHR;
    *out = kw_vkGetPhysicalDeviceWin32PresentationSupportKHR(pd, family);
    return VK_SUCCESS;
}

static int kw_client_extent(VkSurfaceKHR s, VkExtent2D *extent)
{
    RECT r;
    if (!s || !GetClientRect(SURF(s)->hwnd, &r)) return 0;
    extent->width = r.right - r.left;
    extent->height = r.bottom - r.top;
    return 1;
}

struct kw_reply *kw_present(struct kw_link *, HWND, struct jb *);
static VkResult present_one(struct kw_swapchain *sc, uint32_t idx)
{
    VkExtent2D extent;
    if (!kw_client_extent((VkSurfaceKHR)(uintptr_t)sc->surf, &extent)) return VK_ERROR_SURFACE_LOST_KHR;
    if (idx >= sc->n || extent.width != sc->extent.width || extent.height != sc->extent.height)
        return VK_ERROR_OUT_OF_DATE_KHR;
    struct jb msg = {0};
    jb_printf(&msg, "{\"op\":\"present\",\"image\":%u,\"readback\":0}", sc->imgs[idx].id);
    struct kw_link *link = sc->dev->link;
    struct kw_reply *rep = kw_present(link, sc->surf->hwnd, &msg);
    jb_free(&msg);
    int lost = kw_reply_lost(link, rep, "vkQueuePresentKHR");
    reply_free(rep);
    return lost ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}
