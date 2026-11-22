/*
 * CerezaPC Vulkan Engine — Device Features & Extension Setup
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 350 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

static struct {
    VkPhysicalDeviceFeatures2 f2;
    VkPhysicalDeviceVulkan11Features f11;
    VkPhysicalDeviceVulkan12Features f12;
    VkPhysicalDeviceVulkan13Features f13;
    VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT vids;
    VkPhysicalDeviceCustomBorderColorFeaturesEXT cbc;
    VkPhysicalDeviceProvokingVertexFeaturesEXT pv;
    VkPhysicalDeviceIndexTypeUint8FeaturesEXT iu8;
    VkPhysicalDevicePrimitiveTopologyListRestartFeaturesEXT plr;
    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT vad;
    VkPhysicalDeviceExtendedDynamicState3FeaturesEXT eds3;
    VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT gpl;
    VkPhysicalDeviceFaultFeaturesEXT fault;
    struct {
        VkStructureType sType;
        void *pNext;
        VkBool32 f[15];
    } port;
    const char *exts[24];
    uint32_t next;
    int has_vids, has_cbc, has_pv, has_iu8, has_plr, has_vad, has_push, has_eds3, has_fault, debug;
    int has_gpl, ext_gpl, ext_so, has_budget;
    int sg_known;
    uint32_t sg_stages;
    int dyn_a2c;
    VkPhysicalDeviceDriverProperties drv;
    VkPhysicalDeviceMemoryProperties mp;
} D;

static int g_ck_on;

static void vkd_fail(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("nvn_vk: FATAL: ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    fflush(stdout);
    exit(6);
}

#define DBG_ASSERT(c, ...) do { if (D.debug && !(c)) vkd_fail(__VA_ARGS__); } while (0)

#ifndef VK_GPL_DEFAULT
#define VK_GPL_DEFAULT 2
#endif

static int vk_gpl_mode(void) {
    static int m = -1;
    if (m < 0) {
        const char *e = getenv("WT_VK_GPL");
        m = e && e[0] ? atoi(e) : VK_GPL_DEFAULT;
    }
    return m;
}

static void dlss_device_exts(const VkExtensionProperties *dext, uint32_t ndext);
static void **fsr4_device_exts(const VkExtensionProperties *dext, uint32_t ndext, void **tail);

static void vkd_device_info(VkDeviceCreateInfo *di, const VkExtensionProperties *dext, uint32_t ndext) {
    void **tail;
    vkGetPhysicalDeviceFeatures2 = vk_sym("vkGetPhysicalDeviceFeatures2");
    vkGetPhysicalDeviceProperties2 = vk_sym("vkGetPhysicalDeviceProperties2");
    vkGetPhysicalDeviceFormatProperties = vk_sym("vkGetPhysicalDeviceFormatProperties");
    vkGetPhysicalDeviceMemoryProperties = vk_sym("vkGetPhysicalDeviceMemoryProperties");
    vkGetPhysicalDeviceMemoryProperties2 = vk_sym("vkGetPhysicalDeviceMemoryProperties2");
    vkGetDeviceProcAddr = vk_sym("vkGetDeviceProcAddr");
    D.debug = getenv("WT_VK_DEBUG") && atoi(getenv("WT_VK_DEBUG"));

    D.f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    D.f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    D.f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    D.f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    D.f2.pNext = &D.f11;
    D.f11.pNext = &D.f12;
    D.f12.pNext = &D.f13;
    tail = &D.f13.pNext;

    D.exts[D.next++] = "VK_KHR_swapchain";
    if (has_name(dext, ndext, "VK_KHR_portability_subset")) {
        D.exts[D.next++] = "VK_KHR_portability_subset";
        D.port.sType = (VkStructureType)1000163000;
        *tail = &D.port;
        tail = &D.port.pNext;
    }

#define EXT(flag, name, st, stype) \
    if (has_name(dext, ndext, name)) { \
        D.flag = 1; \
        D.exts[D.next++] = name; \
        D.st.sType = stype; \
        *tail = &D.st; \
        tail = &D.st.pNext; \
    }

    if (!(getenv("WT_VK_VIDS") && !atoi(getenv("WT_VK_VIDS")))) {
        EXT(has_vids, "VK_EXT_vertex_input_dynamic_state", vids, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT)
    }
    EXT(has_cbc, "VK_EXT_custom_border_color", cbc, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT)
    EXT(has_pv, "VK_EXT_provoking_vertex", pv, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT)
    EXT(has_iu8, "VK_EXT_index_type_uint8", iu8, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INDEX_TYPE_UINT8_FEATURES_EXT)
    EXT(has_plr, "VK_EXT_primitive_topology_list_restart", plr, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIMITIVE_TOPOLOGY_LIST_RESTART_FEATURES_EXT)
    EXT(has_vad, "VK_EXT_vertex_attribute_divisor", vad, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT)
    if (!(getenv("WT_VK_EDS3") && !atoi(getenv("WT_VK_EDS3")))) {
        EXT(has_eds3, "VK_EXT_extended_dynamic_state3", eds3, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT)
    }

    D.ext_gpl = has_name(dext, ndext, "VK_EXT_graphics_pipeline_library") && has_name(dext, ndext, "VK_KHR_pipeline_library");
    D.ext_so = has_name(dext, ndext, "VK_EXT_shader_object");
    if (D.ext_gpl && vk_gpl_mode()) {
        D.exts[D.next++] = "VK_KHR_pipeline_library";
        EXT(has_gpl, "VK_EXT_graphics_pipeline_library", gpl, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT)
    }
    EXT(has_fault, "VK_EXT_device_fault", fault, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT)
#undef EXT

    {
        const char *e = getenv("WT_VK_CHECKPOINTS");
        g_ck_on = e && atoi(e) && has_name(dext, ndext, "VK_NV_device_diagnostic_checkpoints");
        if (g_ck_on) D.exts[D.next++] = "VK_NV_device_diagnostic_checkpoints";
        if (e && atoi(e)) {
            printf("nvn_vk: WT_VK_CHECKPOINTS=1: %s\n",
                   g_ck_on ? "a checkpoint before every draw and dispatch (VK_NV_device_diagnostic_checkpoints); a lost device prints the last ones the GPU passed"
                           : "the driver has no VK_NV_device_diagnostic_checkpoints: off");
        }
    }

    dlss_device_exts(dext, ndext);
    tail = fsr4_device_exts(dext, ndext, tail);
    if (has_name(dext, ndext, "VK_EXT_memory_budget")) {
        D.has_budget = 1;
        D.exts[D.next++] = "VK_EXT_memory_budget";
    }
    if (has_name(dext, ndext, "VK_KHR_push_descriptor") && !(getenv("WT_VK_PUSH") && !atoi(getenv("WT_VK_PUSH")))) {
        D.has_push = 1;
        D.exts[D.next++] = "VK_KHR_push_descriptor";
    }

    vkGetPhysicalDeviceFeatures2(V.gpu, &D.f2);
    D.has_vids = D.has_vids && D.vids.vertexInputDynamicState;
    D.has_cbc = D.has_cbc && D.cbc.customBorderColors && D.cbc.customBorderColorWithoutFormat;
    D.has_pv = D.has_pv && D.pv.provokingVertexLast;
    D.has_iu8 = D.has_iu8 && D.iu8.indexTypeUint8;
    D.has_plr = D.has_plr && D.plr.primitiveTopologyListRestart;
    D.has_fault = D.has_fault && D.fault.deviceFault;
    D.fault.deviceFaultVendorBinary = VK_FALSE;

    D.has_eds3 = D.has_eds3 && D.eds3.extendedDynamicState3ColorBlendEnable &&
                 D.eds3.extendedDynamicState3ColorBlendEquation &&
                 D.eds3.extendedDynamicState3ColorWriteMask &&
                 D.eds3.extendedDynamicState3PolygonMode &&
                 D.eds3.extendedDynamicState3AlphaToCoverageEnable &&
                 D.eds3.extendedDynamicState3SampleMask &&
                 (D.eds3.extendedDynamicState3DepthClampEnable || !D.f2.features.depthClamp);

    printf("nvn_vk: extended dynamic state 3: %s\n", D.has_eds3 ? "yes" : "no");
    D.has_gpl = D.has_gpl && D.gpl.graphicsPipelineLibrary && D.has_eds3 && D.has_vids;
    printf("nvn_vk: driver support for pipelines without a hold: VK_EXT_graphics_pipeline_library %s, VK_EXT_shader_object %s, extended dynamic state 3 %s, vertex input dynamic state %s | pipeline libraries in use: %s\n",
           D.ext_gpl ? "yes" : "NO", D.ext_so ? "yes" : "NO", D.has_eds3 ? "yes" : "NO", D.has_vids ? "yes" : "NO", D.has_gpl ? "YES" : "no");

    {
        VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        VkPhysicalDeviceVulkan11Properties p11 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES};
        D.drv.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
        p2.pNext = &D.drv;
        D.drv.pNext = &p11;
        vkGetPhysicalDeviceProperties2(V.gpu, &p2);
        D.drv.pNext = NULL;
        D.sg_stages = p11.subgroupSupportedStages;
        D.sg_known = 1;

        if (!(D.sg_stages & VK_SHADER_STAGE_VERTEX_BIT) || !(D.sg_stages & VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT)) {
            printf("nvn_vk: subgroup operations in stages 0x%x only: a vertex or tessellation stage without them is translated as a warp of one lane\n",
                   (unsigned)D.sg_stages);
        }
        const char *e = getenv("WT_VK_DYN_A2C");
        int amd_sc = (D.drv.driverID == VK_DRIVER_ID_AMD_PROPRIETARY) && (strstr(D.drv.driverInfo, "shader compiler") != NULL);
        D.dyn_a2c = D.has_eds3 && (D.has_gpl || (e && e[0] ? atoi(e) != 0 : !amd_sc));
        printf("nvn_vk: driver: %s, %s (id %d); alpha to coverage: %s\n",
               D.drv.driverName, D.drv.driverInfo, (int)D.drv.driverID,
               !D.has_eds3 ? "in the pipeline key" : D.dyn_a2c ? "dynamic state" : "in the pipeline key");
    }

    {
        const char *e = getenv("WT_VK_GPL");
        int m = vk_gpl_mode();
        printf("nvn_vk_path: %s: %s (WT_VK_GPL %s; default %d)\n",
               D.has_gpl && m >= 2 ? "STAGE LIBRARIES + preparation + loading barrier"
                                   : D.has_gpl ? "PAIR LIBRARIES (WT_VK_GPL=1)" : "WHOLE PIPELINES",
               !m ? (e ? "turned off by WT_VK_GPL=0" : "off by default in this build")
                  : D.has_gpl ? "enabled" : !D.ext_gpl ? "no VK_EXT_graphics_pipeline_library" : "driver lacks required features",
               e ? e : "not set", VK_GPL_DEFAULT);
    }

    if (!D.f13.dynamicRendering || !D.f13.synchronization2) {
        vkd_fail("the device lacks dynamicRendering / synchronization2");
    }
    if (!D.has_vids) {
        printf("nvn_vk: NO VK_EXT_vertex_input_dynamic_state: vertex layout is part of pipeline; attribute divisors above 1: %s\n",
               D.has_vad && D.vad.vertexAttributeInstanceRateDivisor ? "yes" : "NO");
    }
    if (!D.f2.features.textureCompressionBC) {
        nvn_vk_missing("a GPU without BC texture compression");
    }
    di->enabledExtensionCount = D.next;
    di->ppEnabledExtensionNames = D.exts;
    di->pNext = &D.f2;
    printf("nvn_vk: features: vertex input dynamic %d, custom border colour %d, provoking vertex last %d, 8-bit indices %d, list restart %d, ASTC %d, depth clamp %d, wide lines %d, robust buffers %d\n",
           D.has_vids, D.has_cbc, D.has_pv, D.has_iu8, D.has_plr,
           (int)D.f2.features.textureCompressionASTC_LDR, (int)D.f2.features.depthClamp,
           (int)D.f2.features.wideLines, (int)D.f2.features.robustBufferAccess);
}
