/*
 * CerezaPC NVN Vulkan 1.3 Backend — Device & Instance Setup
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 300 lines.
 */

#include "nvn_vk_ctx.h"
#include "cereza_log.h"
#include "gfx_options.h"
#include "cvk/cvk.h"

NvnVkContext g_nvn_vk = {0};

static uint32_t find_memory_type(uint32_t type_filter, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mem_props;
    vkGetPhysicalDeviceMemoryProperties(g_nvn_vk.phys_device, &mem_props);
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; i++) {
        if ((type_filter & (1 << i)) && (mem_props.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return 0;
}

static int create_staging_buffer(size_t size) {
    VkBufferCreateInfo buf_info = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (vkCreateBuffer(g_nvn_vk.device, &buf_info, NULL, &g_nvn_vk.staging_buf) != VK_SUCCESS) {
        return 0;
    }

    VkMemoryRequirements mem_reqs;
    vkGetBufferMemoryRequirements(g_nvn_vk.device, g_nvn_vk.staging_buf, &mem_reqs);

    VkMemoryAllocateInfo alloc_info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = mem_reqs.size,
        .memoryTypeIndex = find_memory_type(mem_reqs.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
    };
    if (vkAllocateMemory(g_nvn_vk.device, &alloc_info, NULL, &g_nvn_vk.staging_mem) != VK_SUCCESS) {
        return 0;
    }

    vkBindBufferMemory(g_nvn_vk.device, g_nvn_vk.staging_buf, g_nvn_vk.staging_mem, 0);
    vkMapMemory(g_nvn_vk.device, g_nvn_vk.staging_mem, 0, size, 0, &g_nvn_vk.staging_mapped);
    g_nvn_vk.staging_size = size;
    return 1;
}

int nvn_vk_device_init(SDL_Window *window) {
    if (g_nvn_vk.initialized) return 1;
    g_nvn_vk.sdl_window = window;

    /* Instance Creation */
    Uint32 sdl_ext_count = 0;
    const char *const *sdl_exts = SDL_Vulkan_GetInstanceExtensions(&sdl_ext_count);
    if (!sdl_exts) {
        LOG_E("NVN_VK", "Failed to retrieve SDL3 Vulkan instance extensions: %s", SDL_GetError());
        return 0;
    }

    VkApplicationInfo app_info = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "CerezaPC",
        .applicationVersion = VK_MAKE_VERSION(1, 0, 0),
        .pEngineName = "CerezaVK",
        .engineVersion = VK_MAKE_VERSION(1, 0, 0),
        .apiVersion = VK_API_VERSION_1_3,
    };

    VkInstanceCreateInfo inst_info = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app_info,
        .enabledExtensionCount = sdl_ext_count,
        .ppEnabledExtensionNames = sdl_exts,
    };

    if (vkCreateInstance(&inst_info, NULL, &g_nvn_vk.instance) != VK_SUCCESS) {
        LOG_E("NVN_VK", "Failed to create Vulkan 1.3 instance");
        return 0;
    }

    /* Physical Device Selection */
    uint32_t dev_count = 0;
    vkEnumeratePhysicalDevices(g_nvn_vk.instance, &dev_count, NULL);
    if (dev_count == 0) {
        LOG_E("NVN_VK", "No Vulkan physical devices found");
        return 0;
    }

    VkPhysicalDevice *devices = malloc(dev_count * sizeof(VkPhysicalDevice));
    vkEnumeratePhysicalDevices(g_nvn_vk.instance, &dev_count, devices);

    VkPhysicalDevice best_dev = VK_NULL_HANDLE;
    int best_score = -1;
    for (uint32_t i = 0; i < dev_count; i++) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(devices[i], &props);
        int score = 10;
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score += 1000;
        if (props.apiVersion >= VK_API_VERSION_1_3) score += 500;
        if (score > best_score) {
            best_score = score;
            best_dev = devices[i];
        }
    }
    free(devices);
    g_nvn_vk.phys_device = best_dev;

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(g_nvn_vk.phys_device, &props);
    LOG_I("NVN_VK", "Selected Vulkan GPU: %s (Vulkan %d.%d.%d)",
        props.deviceName,
        VK_VERSION_MAJOR(props.apiVersion),
        VK_VERSION_MINOR(props.apiVersion),
        VK_VERSION_PATCH(props.apiVersion));

    /* Queue Family Selection */
    uint32_t qf_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_nvn_vk.phys_device, &qf_count, NULL);
    VkQueueFamilyProperties *qf_props = malloc(qf_count * sizeof(VkQueueFamilyProperties));
    vkGetPhysicalDeviceQueueFamilyProperties(g_nvn_vk.phys_device, &qf_count, qf_props);

    g_nvn_vk.queue_family = UINT32_MAX;
    for (uint32_t i = 0; i < qf_count; i++) {
        if (qf_props[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            g_nvn_vk.queue_family = i;
            break;
        }
    }
    free(qf_props);

    if (g_nvn_vk.queue_family == UINT32_MAX) {
        LOG_E("NVN_VK", "No graphics queue family found");
        return 0;
    }

    /* Device Creation with Vulkan 1.3 Dynamic Rendering */
    float priority = 1.0f;
    VkDeviceQueueCreateInfo q_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = g_nvn_vk.queue_family,
        .queueCount = 1,
        .pQueuePriorities = &priority,
    };

    const char *dev_exts[] = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };

    VkPhysicalDeviceVulkan13Features vk13_features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .dynamicRendering = VK_TRUE,
        .synchronization2 = VK_TRUE,
    };

    VkPhysicalDeviceFeatures2 dev_features2 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = &vk13_features,
        .features = {
            .samplerAnisotropy = VK_TRUE,
            .textureCompressionBC = VK_TRUE,
        },
    };

    VkDeviceCreateInfo dev_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = &dev_features2,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &q_info,
        .enabledExtensionCount = 1,
        .ppEnabledExtensionNames = dev_exts,
    };

    if (vkCreateDevice(g_nvn_vk.phys_device, &dev_info, NULL, &g_nvn_vk.device) != VK_SUCCESS) {
        LOG_E("NVN_VK", "Failed to create Vulkan 1.3 logical device");
        return 0;
    }

    vkGetDeviceQueue(g_nvn_vk.device, g_nvn_vk.queue_family, 0, &g_nvn_vk.graphics_queue);

    /* Command Pool */
    VkCommandPoolCreateInfo cp_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = g_nvn_vk.queue_family,
    };
    if (vkCreateCommandPool(g_nvn_vk.device, &cp_info, NULL, &g_nvn_vk.cmd_pool) != VK_SUCCESS) {
        LOG_E("NVN_VK", "Failed to create command pool");
        return 0;
    }

    /* Staging buffer for fast CPU->GPU uploads (32 MB) */
    create_staging_buffer(32 * 1024 * 1024);

    g_nvn_vk.dynamic_rendering_supported = 1;
    g_nvn_vk.sync2_supported = 1;
    g_nvn_vk.initialized = 1;

    int pw = 1280, ph = 720;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    nvn_vk_swapchain_init(pw, ph);

    LOG_I("NVN_VK", "Vulkan 1.3 core engine initialized successfully");
    return 1;
}

void nvn_vk_device_shutdown(void) {
    if (!g_nvn_vk.initialized) return;
    vkDeviceWaitIdle(g_nvn_vk.device);

    nvn_vk_swapchain_destroy();

    if (g_nvn_vk.staging_mapped) {
        vkUnmapMemory(g_nvn_vk.device, g_nvn_vk.staging_mem);
        g_nvn_vk.staging_mapped = NULL;
    }
    if (g_nvn_vk.staging_buf) {
        vkDestroyBuffer(g_nvn_vk.device, g_nvn_vk.staging_buf, NULL);
        vkFreeMemory(g_nvn_vk.device, g_nvn_vk.staging_mem, NULL);
    }
    if (g_nvn_vk.cmd_pool) {
        vkDestroyCommandPool(g_nvn_vk.device, g_nvn_vk.cmd_pool, NULL);
    }
    if (g_nvn_vk.device) {
        vkDestroyDevice(g_nvn_vk.device, NULL);
    }
    if (g_nvn_vk.surface) {
        vkDestroySurfaceKHR(g_nvn_vk.instance, g_nvn_vk.surface, NULL);
    }
    if (g_nvn_vk.instance) {
        vkDestroyInstance(g_nvn_vk.instance, NULL);
    }
    memset(&g_nvn_vk, 0, sizeof(g_nvn_vk));
    LOG_I("NVN_VK", "Vulkan 1.3 core engine shut down cleanly");
}

int eden_vk_init(SDL_Window *window);
int eden_vk_is_active(void);
void eden_vk_notify_cpu_write(uint64_t addr, uint64_t size);

void nvn_vk_start(void *hwnd) {
    if (!hwnd) return;
    if (gfx_options()->renderer == GFX_RENDERER_CEREZA) {        /* the project's own engine (src/runtime/cvk) */
        cvk_start(hwnd);
        return;
    }
    if (eden_vk_init((SDL_Window *)hwnd)) {
        return;
    }
    nvn_vk_device_init((SDL_Window *)hwnd);
}

void nvn_vk_report(FILE *out) {
    if (!out) return;
    if (gfx_options()->renderer == GFX_RENDERER_CEREZA) {
        cvk_report(out);
        return;
    }
    if (eden_vk_is_active()) {
        fprintf(out, "Vulkan 1.3 Engine: Eden Vulkan Engine Active, Dynamic Rendering: ON\n");
    } else {
        fprintf(out, "Vulkan 1.3 Engine: %s, Dynamic Rendering: ON\n",
            g_nvn_vk.initialized ? "Active" : "Inactive");
    }
}

unsigned nvn_vk_held_ms(void) {
    return 0;
}

void nvn_vk_memory_written(uint64_t addr, uint64_t size) {
    if (eden_vk_is_active()) {
        eden_vk_notify_cpu_write(addr, size);
        return;
    }
    (void)addr;
    (void)size;
}
