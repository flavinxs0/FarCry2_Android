// Opt-in diagnostic: exercise the Android Vulkan loader and SDL surface without
// creating a D3D9 device or invoking DXVK. This is a driver/swapchain smoke test,
// not a game renderer.
#include <SDL2/SDL.h>
#include <SDL2/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" void *platform_window(void);

namespace {
static void log_vk(const char *what, VkResult result) {
    fprintf(stderr, "[vk-direct-probe] %s: VkResult=%d\n", what, (int)result);
}

static bool ok(const char *what, VkResult result) {
    if (result == VK_SUCCESS) return true;
    log_vk(what, result);
    return false;
}

static uint32_t clamp_extent(uint32_t value, uint32_t lo, uint32_t hi) {
    return std::max(lo, std::min(value, hi));
}
}

extern "C" int platform_run_native_vulkan_probe(void) {
    SDL_Window *window = (SDL_Window *)platform_window();
    if (!window) {
        fprintf(stderr, "[vk-direct-probe] no SDL Vulkan window\n");
        return 1;
    }
    if (SDL_Vulkan_LoadLibrary(nullptr) != 0) {
        fprintf(stderr, "[vk-direct-probe] SDL_Vulkan_LoadLibrary: %s\n", SDL_GetError());
        return 1;
    }
    struct VulkanLoaderRef { ~VulkanLoaderRef() { SDL_Vulkan_UnloadLibrary(); } } loaderRef;
    PFN_vkGetInstanceProcAddr gipa =
        (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    if (!gipa) {
        fprintf(stderr, "[vk-direct-probe] SDL has no Vulkan loader function\n");
        return 1;
    }
    PFN_vkCreateInstance createInstance =
        (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    if (!createInstance) {
        fprintf(stderr, "[vk-direct-probe] vkCreateInstance unavailable\n");
        return 1;
    }

    unsigned int extensionCount = 0;
    if (!SDL_Vulkan_GetInstanceExtensions(window, &extensionCount, nullptr) || !extensionCount) {
        fprintf(stderr, "[vk-direct-probe] SDL extensions: %s\n", SDL_GetError());
        return 1;
    }
    std::vector<const char *> extensions(extensionCount);
    if (!SDL_Vulkan_GetInstanceExtensions(window, &extensionCount, extensions.data())) {
        fprintf(stderr, "[vk-direct-probe] SDL extension list incomplete: %s\n", SDL_GetError());
        return 1;
    }

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Far Cry 2 direct Vulkan probe";
    app.applicationVersion = 1;
    app.pEngineName = "FC2 Android diagnostic";
    app.engineVersion = 1;
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo instanceInfo{};
    instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instanceInfo.pApplicationInfo = &app;
    instanceInfo.enabledExtensionCount = extensionCount;
    instanceInfo.ppEnabledExtensionNames = extensions.data();
    VkInstance instance = VK_NULL_HANDLE;
    VkResult result = createInstance(&instanceInfo, nullptr, &instance);
    if (!ok("vkCreateInstance", result)) return 1;

#define LOAD_INSTANCE(name) \
    PFN_vk##name vk##name = (PFN_vk##name)gipa(instance, "vk" #name); \
    if (!vk##name) { fprintf(stderr, "[vk-direct-probe] missing vk%s\n", #name); return 1; }
    LOAD_INSTANCE(DestroyInstance)
    LOAD_INSTANCE(EnumeratePhysicalDevices)
    LOAD_INSTANCE(GetPhysicalDeviceProperties)
    LOAD_INSTANCE(GetPhysicalDeviceQueueFamilyProperties)
    LOAD_INSTANCE(GetPhysicalDeviceSurfaceSupportKHR)
    LOAD_INSTANCE(GetPhysicalDeviceSurfaceCapabilitiesKHR)
    LOAD_INSTANCE(GetPhysicalDeviceSurfaceFormatsKHR)
    LOAD_INSTANCE(GetPhysicalDeviceSurfacePresentModesKHR)
    LOAD_INSTANCE(CreateDevice)
    LOAD_INSTANCE(DestroySurfaceKHR)
    LOAD_INSTANCE(GetDeviceProcAddr)
#undef LOAD_INSTANCE

    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(window, instance, &surface)) {
        fprintf(stderr, "[vk-direct-probe] SDL_Vulkan_CreateSurface: %s\n", SDL_GetError());
        vkDestroyInstance(instance, nullptr);
        return 1;
    }

    uint32_t physicalCount = 0;
    result = vkEnumeratePhysicalDevices(instance, &physicalCount, nullptr);
    if (!ok("vkEnumeratePhysicalDevices(count)", result) || !physicalCount) {
        fprintf(stderr, "[vk-direct-probe] no Vulkan physical devices\n");
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }
    std::vector<VkPhysicalDevice> physicals(physicalCount);
    result = vkEnumeratePhysicalDevices(instance, &physicalCount, physicals.data());
    if (!ok("vkEnumeratePhysicalDevices", result)) {
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }

    VkPhysicalDevice physical = VK_NULL_HANDLE;
    uint32_t graphicsFamily = UINT32_MAX, presentFamily = UINT32_MAX;
    VkPhysicalDeviceProperties properties{};
    for (VkPhysicalDevice candidate : physicals) {
        vkGetPhysicalDeviceProperties(candidate, &properties);
        uint32_t familyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(familyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, families.data());
        uint32_t gfx = UINT32_MAX, present = UINT32_MAX;
        for (uint32_t i = 0; i < familyCount; ++i) {
            VkBool32 supported = VK_FALSE;
            if (!ok("vkGetPhysicalDeviceSurfaceSupportKHR",
                    vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &supported))) continue;
            if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && gfx == UINT32_MAX) gfx = i;
            if (supported && present == UINT32_MAX) present = i;
        }
        if (gfx != UINT32_MAX && present != UINT32_MAX) {
            physical = candidate;
            graphicsFamily = gfx;
            presentFamily = present;
            vkGetPhysicalDeviceProperties(candidate, &properties);
            break;
        }
    }
    if (physical == VK_NULL_HANDLE) {
        fprintf(stderr, "[vk-direct-probe] no graphics/present queue pair\n");
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }
    fprintf(stderr, "[vk-direct-probe] GPU=%s vendor=%04x device=%04x API=%u.%u.%u driver=%u\n",
            properties.deviceName, properties.vendorID, properties.deviceID,
            VK_VERSION_MAJOR(properties.apiVersion), VK_VERSION_MINOR(properties.apiVersion),
            VK_VERSION_PATCH(properties.apiVersion), properties.driverVersion);

    const float priority = 1.0f;
    std::vector<VkDeviceQueueCreateInfo> queueInfos;
    VkDeviceQueueCreateInfo q{};
    q.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    q.queueFamilyIndex = graphicsFamily;
    q.queueCount = 1;
    q.pQueuePriorities = &priority;
    queueInfos.push_back(q);
    if (presentFamily != graphicsFamily) {
        q.queueFamilyIndex = presentFamily;
        queueInfos.push_back(q);
    }
    const char *deviceExtensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkDeviceCreateInfo deviceInfo{};
    deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceInfo.queueCreateInfoCount = (uint32_t)queueInfos.size();
    deviceInfo.pQueueCreateInfos = queueInfos.data();
    deviceInfo.enabledExtensionCount = 1;
    deviceInfo.ppEnabledExtensionNames = deviceExtensions;
    VkDevice device = VK_NULL_HANDLE;
    result = vkCreateDevice(physical, &deviceInfo, nullptr, &device);
    if (!ok("vkCreateDevice", result)) {
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }
#define LOAD_DEVICE(name) \
    PFN_vk##name vk##name = (PFN_vk##name)vkGetDeviceProcAddr(device, "vk" #name); \
    if (!vk##name) { fprintf(stderr, "[vk-direct-probe] missing vk%s\n", #name); return 1; }
    LOAD_DEVICE(DestroyDevice)
    LOAD_DEVICE(GetDeviceQueue)
    LOAD_DEVICE(DeviceWaitIdle)
    LOAD_DEVICE(CreateSwapchainKHR)
    LOAD_DEVICE(DestroySwapchainKHR)
    LOAD_DEVICE(GetSwapchainImagesKHR)
    LOAD_DEVICE(AcquireNextImageKHR)
    LOAD_DEVICE(CreateSemaphore)
    LOAD_DEVICE(DestroySemaphore)
    LOAD_DEVICE(CreateCommandPool)
    LOAD_DEVICE(DestroyCommandPool)
    LOAD_DEVICE(AllocateCommandBuffers)
    LOAD_DEVICE(BeginCommandBuffer)
    LOAD_DEVICE(CmdPipelineBarrier)
    LOAD_DEVICE(CmdClearColorImage)
    LOAD_DEVICE(EndCommandBuffer)
    LOAD_DEVICE(QueueSubmit)
    LOAD_DEVICE(QueuePresentKHR)
#undef LOAD_DEVICE

    VkQueue graphicsQueue = VK_NULL_HANDLE, presentQueue = VK_NULL_HANDLE;
    vkGetDeviceQueue(device, graphicsFamily, 0, &graphicsQueue);
    vkGetDeviceQueue(device, presentFamily, 0, &presentQueue);
    VkSurfaceCapabilitiesKHR caps{};
    result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps);
    if (!ok("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", result) ||
        !(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        fprintf(stderr, "[vk-direct-probe] swapchain images cannot be transfer destinations\n");
        vkDestroyDevice(device, nullptr);
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }
    uint32_t formatCount = 0;
    result = vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &formatCount, nullptr);
    if (!ok("vkGetPhysicalDeviceSurfaceFormatsKHR(count)", result) || !formatCount) {
        vkDestroyDevice(device, nullptr);
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    result = vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &formatCount, formats.data());
    if (!ok("vkGetPhysicalDeviceSurfaceFormatsKHR", result)) {
        vkDestroyDevice(device, nullptr);
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }
    VkSurfaceFormatKHR chosen = formats[0];
    for (const auto &f : formats) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) {
            chosen = f;
            break;
        }
    }
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        int width = 0, height = 0;
        SDL_Vulkan_GetDrawableSize(window, &width, &height);
        extent.width = clamp_extent((uint32_t)std::max(width, 1), caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = clamp_extent((uint32_t)std::max(height, 1), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount && imageCount > caps.maxImageCount) imageCount = caps.maxImageCount;
    VkCompositeAlphaFlagBitsKHR composite = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & composite)) {
        const VkCompositeAlphaFlagBitsKHR candidates[] = {
            VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
            VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR
        };
        for (VkCompositeAlphaFlagBitsKHR c : candidates) if (caps.supportedCompositeAlpha & c) { composite = c; break; }
    }
    VkSwapchainCreateInfoKHR swapInfo{};
    swapInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    swapInfo.surface = surface;
    swapInfo.minImageCount = imageCount;
    swapInfo.imageFormat = chosen.format;
    swapInfo.imageColorSpace = chosen.colorSpace;
    swapInfo.imageExtent = extent;
    swapInfo.imageArrayLayers = 1;
    swapInfo.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    uint32_t families[] = { graphicsFamily, presentFamily };
    if (graphicsFamily != presentFamily) {
        swapInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        swapInfo.queueFamilyIndexCount = 2;
        swapInfo.pQueueFamilyIndices = families;
    } else {
        swapInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }
    swapInfo.preTransform = caps.currentTransform;
    swapInfo.compositeAlpha = composite;
    swapInfo.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    swapInfo.clipped = VK_TRUE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    result = vkCreateSwapchainKHR(device, &swapInfo, nullptr, &swapchain);
    if (!ok("vkCreateSwapchainKHR", result)) {
        vkDestroyDevice(device, nullptr);
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }
    uint32_t swapImageCount = 0;
    result = vkGetSwapchainImagesKHR(device, swapchain, &swapImageCount, nullptr);
    if (!ok("vkGetSwapchainImagesKHR(count)", result) || !swapImageCount) {
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        vkDestroyDevice(device, nullptr);
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }
    std::vector<VkImage> images(swapImageCount);
    result = vkGetSwapchainImagesKHR(device, swapchain, &swapImageCount, images.data());
    if (!ok("vkGetSwapchainImagesKHR", result)) {
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        vkDestroyDevice(device, nullptr);
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = graphicsFamily;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    result = vkCreateCommandPool(device, &poolInfo, nullptr, &commandPool);
    if (!ok("vkCreateCommandPool", result)) {
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        vkDestroyDevice(device, nullptr);
        vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
        return 1;
    }
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = commandPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;
    VkCommandBuffer command = VK_NULL_HANDLE;
    result = vkAllocateCommandBuffers(device, &allocInfo, &command);
    if (!ok("vkAllocateCommandBuffers", result)) return 1;
    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkSemaphore acquired = VK_NULL_HANDLE, rendered = VK_NULL_HANDLE;
    result = vkCreateSemaphore(device, &semInfo, nullptr, &acquired);
    if (!ok("vkCreateSemaphore(acquire)", result)) return 1;
    result = vkCreateSemaphore(device, &semInfo, nullptr, &rendered);
    if (!ok("vkCreateSemaphore(render)", result)) return 1;
    uint32_t imageIndex = 0;
    result = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, acquired, VK_NULL_HANDLE, &imageIndex);
    if (!ok("vkAcquireNextImageKHR", result)) return 1;
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vkBeginCommandBuffer(command, &begin);
    if (!ok("vkBeginCommandBuffer", result)) return 1;
    VkImageMemoryBarrier toTransfer{};
    toTransfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toTransfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransfer.image = images[imageIndex];
    toTransfer.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toTransfer);
    VkClearColorValue color = {{ 0.04f, 0.34f, 0.22f, 1.0f }};
    VkImageSubresourceRange range{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(command, images[imageIndex], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
    VkImageMemoryBarrier toPresent{};
    toPresent.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toPresent.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    toPresent.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toPresent.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toPresent.image = images[imageIndex];
    toPresent.subresourceRange = range;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toPresent);
    result = vkEndCommandBuffer(command);
    if (!ok("vkEndCommandBuffer", result)) return 1;
    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &acquired;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &command;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &rendered;
    result = vkQueueSubmit(graphicsQueue, 1, &submit, VK_NULL_HANDLE);
    if (!ok("vkQueueSubmit", result)) return 1;
    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &rendered;
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain;
    present.pImageIndices = &imageIndex;
    result = vkQueuePresentKHR(presentQueue, &present);
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        log_vk("vkQueuePresentKHR", result);
        return 1;
    }
    result = vkDeviceWaitIdle(device);
    if (!ok("vkDeviceWaitIdle", result)) return 1;
    fprintf(stderr, "[vk-direct-probe] PASS: presented direct Vulkan clear frame %ux%u format=%d\n",
            extent.width, extent.height, (int)chosen.format);
    fprintf(stderr, "[vk-direct-probe] frame remains visible; press Android Back or close the window to exit\n");
    bool running = true;
    Uint32 nextHeartbeat = SDL_GetTicks() + 10000;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT || event.type == SDL_APP_TERMINATING ||
                (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE) ||
                (event.type == SDL_KEYDOWN &&
                 (event.key.keysym.sym == SDLK_ESCAPE || event.key.keysym.sym == SDLK_AC_BACK))) {
                fprintf(stderr, "[vk-direct-probe] exit event=%u; beginning teardown\n", event.type);
                running = false;
                break;
            }
        }
        if (running && SDL_TICKS_PASSED(SDL_GetTicks(), nextHeartbeat)) {
            fprintf(stderr, "[vk-direct-probe] still active; frame presented successfully\n");
            nextHeartbeat = SDL_GetTicks() + 10000;
        }
        if (running) SDL_Delay(50);
    }
    fprintf(stderr, "[vk-direct-probe] waiting for Vulkan device idle\n");
    result = vkDeviceWaitIdle(device);
    if (!ok("vkDeviceWaitIdle(teardown)", result)) return 1;
    fprintf(stderr, "[vk-direct-probe] destroying semaphores and command pool\n");
    vkDestroySemaphore(device, rendered, nullptr);
    vkDestroySemaphore(device, acquired, nullptr);
    vkDestroyCommandPool(device, commandPool, nullptr);
    fprintf(stderr, "[vk-direct-probe] destroying swapchain/device/surface/instance\n");
    vkDestroySwapchainKHR(device, swapchain, nullptr);
    vkDestroyDevice(device, nullptr);
    vkDestroySurfaceKHR(instance, surface, nullptr);
    vkDestroyInstance(instance, nullptr);
    fprintf(stderr, "[vk-direct-probe] Vulkan objects destroyed; returning to SDL\n");
    return 0;
}
