/*
 * CerezaPC Vulkan Engine — HDR Swapchain, Tone-Mapping & Color Management
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 450 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "plat.h"

static float hdr_white(void) { float w = gfx_options()->hdr_paper_white; return w > 0 ? w : (float)g_hdr_white_mn / 1000.0f; }
static float hdr_peak(void) {                      /* never below the white */
    float w = hdr_white(), p = gfx_options()->hdr_peak > 0 ? gfx_options()->hdr_peak : g_hdr_peak_mn > 0 ? (float)g_hdr_peak_mn / 1000.0f : 1000.0f;      /* shortcut: Windows is not asked for the monitor's peak (IDXGIOutput6::GetDesc1), hdr_peak says it */
    return p > w ? p : w;
}
/* What the tone map stages are made for (g_hdr_var; render thread, at a present): 0 = nothing above white (SDR, or a peak
 * within an eighth of the white). */
static LONG hdr_var(void) {
    if (!V.hdr) return 0;
    LONG e = (LONG)(hdr_peak() / hdr_white() * 8.0f + 0.5f);
    return e <= 8 ? 0 : (e > 1000 ? 1000 : e) | (gfx_options()->hdr_srgb ? 1 << 30 : 0);
}
#ifdef _WIN32
typedef struct { UINT32 type, size; LUID adapter; UINT32 id; } HdrDcHead;      /* DISPLAYCONFIG_DEVICE_INFO_HEADER and the answers used (wingdi.h; declared here for any SDK) */
typedef struct { HdrDcHead h; WCHAR gdi[32]; } HdrDcSource;                                                    /* type 1: the source's GDI name (\\.\DISPLAY1) */
typedef struct { HdrDcHead h; UINT32 flags, tech; UINT16 mfg, product; UINT32 conn; WCHAR name[64], path[128]; } HdrDcTarget;      /* type 2: the monitor's name */
typedef struct { HdrDcHead h; UINT32 value, encoding, bits; } HdrDcColor;       /* type 9: value bit 1 advanced colour on, bit 2 wide colour enforced (SDR with colour management) */
typedef struct { HdrDcHead h; UINT32 value, encoding, bits, mode; } HdrDcColor2;      /* type 15 (Windows 11 24H2): mode 2 = HDR */
typedef struct { HdrDcHead h; UINT32 level; } HdrDcWhite;                       /* type 11: the SDR white level, 1000 = 80 nits */
typedef struct { LUID sa; UINT32 sid, smode, sflags; LUID ta; UINT32 tid, tmode, tech, rot, scale, rn, rd, scan; BOOL avail; UINT32 tflags, flags; } HdrPath;      /* DISPLAYCONFIG_PATH_INFO */
typedef struct { UINT32 type, id; LUID adapter; BYTE info[48]; } HdrMode;      /* DISPLAYCONFIG_MODE_INFO */
static LONG (WINAPI *g_dc_sizes)(UINT32, UINT32 *, UINT32 *);
static LONG (WINAPI *g_dc_query)(UINT32, UINT32 *, HdrPath *, UINT32 *, HdrMode *, void *);
static LONG (WINAPI *g_dc_info)(HdrDcHead *);
static int hdr_dc(HdrDcHead *h, UINT32 type, UINT32 size, LUID a, UINT32 id) { h->type = type; h->size = size; h->adapter = a; h->id = id; return g_dc_info(h) == ERROR_SUCCESS; }
static void hdr_query(void) {                      /* the render thread the first time, then the watch thread */
    if (!g_dc_info) {
        HMODULE u = GetModuleHandleA("user32.dll");
        g_dc_sizes = u ? (void *)GetProcAddress(u, "GetDisplayConfigBufferSizes") : NULL; g_dc_query = u ? (void *)GetProcAddress(u, "QueryDisplayConfig") : NULL;
        g_dc_info = u ? (void *)GetProcAddress(u, "DisplayConfigGetDeviceInfo") : NULL;
        if (!g_dc_sizes || !g_dc_query || !g_dc_info) { g_dc_info = NULL; InterlockedExchange(&g_hdr_on, 0); return; }
    }
    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof mi); mi.cbSize = sizeof mi;
    HMONITOR mon = MonitorFromWindow(V.hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon || !GetMonitorInfoW(mon, (MONITORINFO *)&mi)) return;
    UINT32 np = 0, nm = 0;
    if (g_dc_sizes(2 /* QDC_ONLY_ACTIVE_PATHS */, &np, &nm) != ERROR_SUCCESS || !np) return;
    HdrPath *p = calloc(np, sizeof *p);
    HdrMode *m = calloc(nm + 1, sizeof *m);
    int found = 0, on = 0;
    LONG white = 80000;
    WCHAR name[64] = L"?";
    if (p && m && g_dc_query(2, &np, p, &nm, m, NULL) == ERROR_SUCCESS) {
        for (UINT32 i = 0; i < np && !found; i++) {
            HdrDcSource s; HdrDcColor2 c2; HdrDcColor c; HdrDcWhite w; HdrDcTarget t;
            memset(&s, 0, sizeof s); memset(&c2, 0, sizeof c2); memset(&c, 0, sizeof c); memset(&w, 0, sizeof w); memset(&t, 0, sizeof t);
            if (!hdr_dc(&s.h, 1, sizeof s, p[i].sa, p[i].sid) || wcscmp(s.gdi, mi.szDevice)) continue;
            found = 1;
            if (hdr_dc(&c2.h, 15, sizeof c2, p[i].ta, p[i].tid)) on = c2.mode == 2;
            else if (hdr_dc(&c.h, 9, sizeof c, p[i].ta, p[i].tid)) on = (c.value & 2) && !(c.value & 4);
            if (hdr_dc(&w.h, 11, sizeof w, p[i].ta, p[i].tid) && w.level >= 1000 && w.level <= 100000) white = (LONG)w.level * 80;
            if (hdr_dc(&t.h, 2, sizeof t, p[i].ta, p[i].tid) && t.name[0]) memcpy(name, t.name, sizeof name);
        }
    }
    free(p); free(m);
    if (!found) return;                            /* the monitor is not among the active paths (a moment of a display change): asked again in a second */
    name[63] = 0;
    LONG was = InterlockedExchange(&g_hdr_on, on), was_w = InterlockedExchange(&g_hdr_white_mn, white);
    if (was != on || (on && (was_w - white > 500 || white - was_w > 500))) {
        if (on) printf("nvn_vk_hdr: monitor '%ls': Windows HDR is on, SDR content brightness %.0f nits\n", name, (double)white / 1000.0);
        else printf("nvn_vk_hdr: monitor '%ls': Windows HDR is off\n", name);
        fflush(stdout);
    }
}
static DWORD WINAPI hdr_watch(LPVOID arg) { (void)arg; for (;;) { Sleep(1000); hdr_query(); } return 0; }
#else
static void hdr_query(void) {                      /* [witchtime] Linux, the render thread at every present: SDL's window properties */
    SDL_PropertiesID p = SDL_GetWindowProperties((SDL_Window *)V.hwnd);
    LONG on = SDL_GetBooleanProperty(p, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false);
    /* [#180] The desktop shows 203 nits of a PQ or scRGB picture (their reference white, color-management-v1) at its own
     * brightness of SDR programs, so that is the white, and the monitor's peak in the picture's nits is 203 x the headroom.
     * SDL's SDR white is the reference of the desktop's preferred description (80 on KDE), not of ours: white at 80 was
     * 0.39 of the desktop's white. */
    LONG white = 203000;
    LONG peak = on ? (LONG)((float)white * SDL_GetFloatProperty(p, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f)) : 0;
    LONG was = InterlockedExchange(&g_hdr_on, on), was_p = InterlockedExchange(&g_hdr_peak_mn, peak);
    InterlockedExchange(&g_hdr_white_mn, white);
    if (was != on || (on && (was_p - peak > 500 || peak - was_p > 500))) {
        if (on) printf("nvn_vk_hdr: the desktop's HDR is on for the window: the monitor's peak is %.2f times the desktop's white (white 203 nits in the picture, peak %.0f)\n", (double)peak / (double)white, (double)peak / 1000.0);
        else printf("nvn_vk_hdr: the desktop's HDR is off for the window (or the session is not Wayland)\n");
        fflush(stdout);
    }
}
#endif
/* What the next swapchain is: 0 SDR, 1 HDR10, 2 scRGB (render thread). */
static int hdr_mode_want(void) {
    const GfxOptions *o = gfx_options();
    if (o->hdr == 1 || g_hdr.broken) return 0;
    int mode = o->hdr_scrgb ? 2 : 1;
    if (!(mode == 2 ? V.scrgb : V.hdr10).format) {
        if (!g_hdr.said_none) { g_hdr.said_none = 1; printf("nvn_vk_hdr: the driver offers no %s swapchain for this window: the picture goes out as SDR\n", mode == 2 ? "scRGB" : "HDR10"); fflush(stdout); }
        return 0;
    }
#ifdef _WIN32
    if (g_hdr_on < 0) {                            /* the first time: asked here, then once a second on a thread of its own */
        hdr_query();
        if (g_hdr_on < 0) InterlockedExchange(&g_hdr_on, 0);
        HANDLE th = CreateThread(NULL, 0, hdr_watch, NULL, 0, NULL);
        if (th) { SetThreadPriority(th, THREAD_PRIORITY_LOWEST); CloseHandle(th); }
    }
    return o->hdr == 2 || g_hdr_on == 1 ? mode : 0;
#else
    hdr_query();
    return o->hdr == 2 || g_hdr_on == 1 ? mode : 0;
#endif
}
/* swapchain_create (make = 1): says what the new swapchain is (its images' views are made by hdr_pass at their first use:
 * nvn_vk_init makes the first swapchain before vkd_init has these functions); swapchain_destroy and the shutdown (0, the
 * device idle): the views and the 8-bit picture go. */
static void hdr_views(int make) {
    for (int i = 0; i < 16; i++) if (V.views[i]) { vkDestroyImageView(V.device, V.views[i], NULL); V.views[i] = NULL; }
    if (!make) {
        if (g_hdr.img) { vkDestroyImageView(V.device, g_hdr.view, NULL); vkDestroyImage(V.device, g_hdr.img, NULL); vmem_free(g_hdr.mem); g_hdr.img = NULL; g_hdr.view = NULL; }
        return;
    }
    if (V.hdr != g_hdr.mode_said) {
        if (V.hdr || g_hdr.mode_said > 0) printf("nvn_vk_hdr: the picture goes out as %s, %ux%u\n", V.hdr == 2 ? "scRGB (16-bit floating point, linear)" : V.hdr ? "HDR10 (10 bits, PQ, BT.2020)" : "SDR (8 bits, sRGB)",
                                                 V.extent.width, V.extent.height);
        g_hdr.mode_said = V.hdr; fflush(stdout);
    }
}
/* The 8-bit picture vk_present2 blits into in HDR: the format of the window texture's colour class (the SDR swapchain's),
 * read by the pass through a UNORM view (the stored values). Made at the first HDR frame after a swapchain was made. */
static VkImage hdr_picture(VkFormat fmt) {
    if (g_hdr.img && (g_hdr.fmt != fmt || g_hdr.w != V.extent.width || g_hdr.h != V.extent.height)) {      /* not expected: those changes make the swapchain again */
        vkDeviceWaitIdle(V.device);
        vkDestroyImageView(V.device, g_hdr.view, NULL); vkDestroyImage(V.device, g_hdr.img, NULL); vmem_free(g_hdr.mem); g_hdr.img = NULL; g_hdr.view = NULL;
    }
    if (!g_hdr.img) {
        VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        VkMemoryRequirements rq;
        ci.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT; ci.imageType = VK_IMAGE_TYPE_2D; ci.format = fmt;
        ci.extent.width = V.extent.width; ci.extent.height = V.extent.height; ci.extent.depth = 1; ci.mipLevels = 1; ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL; ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;      /* SRC: the panel's opening reads it (pcm_gpu_draw) */
        ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VKC(vkCreateImage(V.device, &ci, NULL, &g_hdr.img));
        vkGetImageMemoryRequirements(V.device, g_hdr.img, &rq);
        g_hdr.mem = vmem_alloc(rq, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
        VKC(vkBindImageMemory(V.device, g_hdr.img, g_hdr.mem.mem, g_hdr.mem.off));
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = g_hdr.img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = VK_FORMAT_B8G8R8A8_UNORM;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
        VKC(vkCreateImageView(V.device, &vi, NULL, &g_hdr.view));
        g_hdr.fmt = fmt; g_hdr.w = V.extent.width; g_hdr.h = V.extent.height;
    }
    return g_hdr.img;
}
static const char k_hdr_vs[] = "#version 460\nvoid main() { gl_Position = vec4(vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0, 0.0, 1.0); }\n";
static const char k_hdr_fs[] =
    "#version 460\n"
    "layout(set = 0, binding = 0) uniform sampler2D u_pic;\n"
    "layout(set = 0, binding = 1) uniform sampler2D u_tm;\n"      /* [witchtime] the tone map's target (hdr_tm_view); rect.z 0: none */
    "layout(push_constant) uniform PC { float scale; int pq; int srgb; float top; vec4 rect; } pc;\n"
    "layout(location = 0) out vec4 o_col;\n"
    "void main() {\n"
    "    vec3 c = texelFetch(u_pic, ivec2(gl_FragCoord.xy), 0).rgb;\n"
    "    vec2 uv = (gl_FragCoord.xy - pc.rect.xy) / max(pc.rect.zw, vec2(1.0));\n"
    "    if (pc.rect.z > 0.0 && uv == clamp(uv, 0.0, 1.0)) {\n"
    "        vec3 t = min(textureLod(u_tm, uv, 0.0).rgb, 64.0);\n"      /* (an infinity of the 11-bit format) */
    "        vec3 d = abs(c - min(t, 1.0));\n"                         /* the picture against the scene the tone map drew */
    "        c += max(t - 1.0, 0.0) * (1.0 - smoothstep(0.06, 0.25, max(d.r, max(d.g, d.b))));\n"
    "    }\n"
    "    vec3 l = pc.srgb != 0 ? mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), greaterThan(c, vec3(0.04045))) : pow(c, vec3(2.2));\n"
    "    l = min(l * pc.scale, vec3(pc.top));\n"   /* HDR10: nits / 10000; scRGB: nits / 80; top: the peak (what the HUD adds over a bright scene ends there) */
    "    if (pc.pq != 0) {\n"                      /* BT.709 -> BT.2020, then the PQ curve (SMPTE ST 2084) */
    "        l = mat3(0.6274040, 0.0690970, 0.0163916, 0.3292820, 0.9195400, 0.0880132, 0.0433136, 0.0113612, 0.8955950) * l;\n"
    "        vec3 p = pow(clamp(l, 0.0, 1.0), vec3(0.1593017578125));\n"
    "        l = pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), vec3(78.84375));\n"
    "    }\n"
    "    o_col = vec4(l, 1.0);\n"
    "}\n";
static VkPipeline hdr_pipeline(VkFormat cf) {
    if (g_hdr.pipe && g_hdr.pipe_fmt == cf) return g_hdr.pipe;
    if (!g_hdr.pl) {
        g_hdr.vs = module_from_glsl(0, k_hdr_vs, "HDR output, vertex stage", &g_spv_unused);
        g_hdr.fs = module_from_glsl(1, k_hdr_fs, "HDR output, fragment stage", &g_spv_unused);
        if (!g_hdr.vs || !g_hdr.fs) return NULL;
        VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = si.minFilter = VK_FILTER_LINEAR; si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;      /* (the picture is fetched by texel; the tone map's target is of another size) */
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VKC(vkCreateSampler(V.device, &si, NULL, &g_hdr.smp));
        VkDescriptorSetLayoutBinding b[2] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL}, {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL}};
        VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = 2; li.pBindings = b;
        VKC(vkCreateDescriptorSetLayout(V.device, &li, NULL, &g_hdr.dl));
        VkPushConstantRange pr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32};
        VkPipelineLayoutCreateInfo pli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.setLayoutCount = 1; pli.pSetLayouts = &g_hdr.dl; pli.pushConstantRangeCount = 1; pli.pPushConstantRanges = &pr;
        VKC(vkCreatePipelineLayout(V.device, &pli, NULL, &g_hdr.pl));
        VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16};
        VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpi.maxSets = 8; dpi.poolSizeCount = 1; dpi.pPoolSizes = &ps;
        VKC(vkCreateDescriptorPool(V.device, &dpi, NULL, &g_hdr.dp));
        VkDescriptorSetLayout dls[8];
        for (int i = 0; i < 8; i++) dls[i] = g_hdr.dl;
        VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = g_hdr.dp; ai.descriptorSetCount = 8; ai.pSetLayouts = dls;
        VKC(vkAllocateDescriptorSets(V.device, &ai, g_hdr.set));
    }
    if (g_hdr.pipe) { vkDestroyPipeline(V.device, g_hdr.pipe, NULL); g_hdr.pipe = NULL; }      /* another swapchain format: the device was idle (swapchain_destroy) */
    VkPipelineShaderStageCreateInfo st[2];
    memset(st, 0, sizeof st);
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = g_hdr.vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = g_hdr.fs; st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vps = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vps.viewportCount = 1; vps.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState ba;
    memset(&ba, 0, sizeof ba); ba.colorWriteMask = 0xf;
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &ba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2; ds.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo ren = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ren.colorAttachmentCount = 1; ren.pColorAttachmentFormats = &cf;
    VkGraphicsPipelineCreateInfo gi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gi.pNext = &ren; gi.stageCount = 2; gi.pStages = st; gi.pVertexInputState = &vin; gi.pInputAssemblyState = &ia; gi.pViewportState = &vps;
    gi.pRasterizationState = &rs; gi.pMultisampleState = &ms; gi.pColorBlendState = &cb; gi.pDynamicState = &ds; gi.layout = g_hdr.pl;
    VkResult r = vkCreateGraphicsPipelines(V.device, NULL, 1, &gi, NULL, &g_hdr.pipe);
    if (r != VK_SUCCESS) { printf("nvn_vk_hdr: THE DRIVER REFUSED the HDR pass's pipeline (%s): the picture goes out as SDR\n", vk_result_name(r)); fflush(stdout); g_hdr.pipe = NULL; return NULL; }
    g_hdr.pipe_fmt = cf;
    return g_hdr.pipe;
}
/* [witchtime] The tone map's target of the frame being presented as a sampled image; NULL: none (no tone map draw in this
 * frame, the game's picture is not in the window, or the target cannot hold more than white). No pass is open. */
static VkImageView hdr_tm_view(void) {
    Tex *t = g_hdr_tm;
    VTex *vt = t && !t->dead ? t->vk : NULL;
    EView e;
    if (!g_hdr_var || !vt || g_hdr_tm_frame != g_hdr.frame || g_hdr.rect[2] <= 0 || vt->samples != 1 || (vt->fmt != VK_FORMAT_B10G11R11_UFLOAT_PACK32 && vt->fmt != VK_FORMAT_R16G16B16A16_SFLOAT)) return NULL;
    eview_of(t, vt, NULL, &e); e.lvl0 = 0; e.nlvl = 1; e.dsmode = 0; e.swz[0] = 2; e.swz[1] = 3; e.swz[2] = 4; e.swz[3] = 5;
    vt_layout(vt, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return vt_view(vt, &e, DIM_2D, 0);
}
/* TEST ONLY: WT_HDR_SHOT=<frame>: the swapchain image of that presented frame, as the HDR pass wrote it, into
 * <WT_SHOT_DIR>/hdr_<frame>_<w>x<h>_<VkFormat>.raw (rows top first). Needs a swapchain that can be read (g_sc_src). */
static struct { VkBuffer buf; VMem mem; uint64_t size; char path[300]; } g_hdr_shot;
static void hdr_shot_copy(uint32_t index) {        /* the swapchain image is in COLOR_ATTACHMENT_OPTIMAL, and is again after */
    static LONG64 want = -2;
    if (want == -2) want = getenv("WT_HDR_SHOT") ? atoll(getenv("WT_HDR_SHOT")) : -1;
    if (g_hdr.frame != want || !g_sc_src || g_hdr_shot.buf) return;
    VkBufferImageCopy c;
    const char *dir = getenv("WT_SHOT_DIR");
    int bpp = V.hdr == 2 ? 8 : 4;
    memset(&c, 0, sizeof c);
    c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; c.imageSubresource.layerCount = 1; c.imageExtent.width = V.extent.width; c.imageExtent.height = V.extent.height; c.imageExtent.depth = 1;
    g_hdr_shot.size = (uint64_t)V.extent.width * V.extent.height * (uint64_t)bpp;
    g_hdr_shot.buf = vbuf_new(g_hdr_shot.size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &g_hdr_shot.mem);
    snprintf(g_hdr_shot.path, sizeof g_hdr_shot.path, "%s%shdr_%lld_%ux%u_%d.raw", dir ? dir : "", dir ? "/" : "", (long long)want, V.extent.width, V.extent.height, (int)(V.hdr == 2 ? V.scrgb.format : V.hdr10.format));
    image_barrier(V.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vkCmdCopyImageToBuffer(R.cmd, V.images[index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_hdr_shot.buf, 1, &c);
    image_barrier(V.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
}
static void hdr_shot_write(void) {                 /* at the next present */
    if (!g_hdr_shot.buf) return;
    cmd_wait_all();
    FILE *f = fopen(g_hdr_shot.path, "wb");
    if (f) { fwrite(g_hdr_shot.mem.map, 1, (size_t)g_hdr_shot.size, f); fclose(f); printf("nvn_vk_hdr: TEST: %s written\n", g_hdr_shot.path); }
    vkDestroyBuffer(V.device, g_hdr_shot.buf, NULL); vmem_free(g_hdr_shot.mem); g_hdr_shot.buf = NULL; g_hdr_shot.size = 0;
}
/* vk_present2 in HDR: the 8-bit picture (TRANSFER_DST, written this frame) into the swapchain image, left in PRESENT_SRC. */
static void hdr_pass(uint32_t index, VkImage pic) {
    const GfxOptions *o = gfx_options();
    VkImageView tm = hdr_tm_view();
    image_barrier(pic, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    image_barrier(V.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    VkFormat sf = V.hdr == 2 ? V.scrgb.format : V.hdr10.format;
    VkPipeline p = hdr_pipeline(sf);
    if (p && index < 16 && !V.views[index]) {      /* this swapchain image's view, at its first use */
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = V.images[index]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = sf;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
        VKC(vkCreateImageView(V.device, &vi, NULL, &V.views[index]));
    }
    if (p && index < 16 && V.views[index]) {
        VkDescriptorSet set = g_hdr.set[g_hdr.iset++ & 7];
        {   VkDescriptorImageInfo ii[2] = {{g_hdr.smp, g_hdr.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {g_hdr.smp, tm ? tm : g_hdr.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
            VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
            for (int i = 0; i < 2; i++) { w[i].dstSet = set; w[i].dstBinding = (uint32_t)i; w[i].descriptorCount = 1; w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[i].pImageInfo = &ii[i]; }
            vkUpdateDescriptorSets(V.device, 2, w, 0, NULL);
        }
        float white = hdr_white(), peak = hdr_peak();
        if (white != g_hdr.white_said || peak != g_hdr.peak_said) {
            g_hdr.white_said = white; g_hdr.peak_said = peak;
            printf("nvn_vk_hdr: the game's white is %.0f nits (%s), its values read with %s; the scene's bright parts go up to %.0f nits (%s)\n", (double)white,
                   o->hdr_paper_white > 0 ? "hdr_paper_white" : "auto: the desktop's brightness of SDR programs", o->hdr_srgb ? "the sRGB curve" : "gamma 2.2",
                   (double)peak, o->hdr_peak > 0 ? "hdr_peak" : g_hdr_peak_mn > 0 ? "auto: the monitor's peak" : "auto: 1000");
            fflush(stdout);
        }
        struct { float scale; int32_t pq, srgb; float top, rect[4]; } pc = {V.hdr == 2 ? white / 80.0f : white / 10000.0f, V.hdr != 2, o->hdr_srgb, V.hdr == 2 ? peak / 80.0f : peak / 10000.0f,
                                                                           {g_hdr.rect[0], g_hdr.rect[1], tm ? g_hdr.rect[2] : 0.0f, g_hdr.rect[3]}};
        VkRenderingAttachmentInfo ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        ca.imageView = V.views[index]; ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea.extent = V.extent; ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &ca;
        VkViewport vp = {0, 0, (float)V.extent.width, (float)V.extent.height, 0, 1};
        VkRect2D sc = {{0, 0}, V.extent};
        vkCmdBeginRendering(R.cmd, &ri);
        vkCmdBindPipeline(R.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        vkCmdSetViewport(R.cmd, 0, 1, &vp); vkCmdSetScissor(R.cmd, 0, 1, &sc);
        vkCmdBindDescriptorSets(R.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_hdr.pl, 0, 1, &set, 0, NULL);
        vkCmdPushConstants(R.cmd, g_hdr.pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(R.cmd, 3, 1, 0, 0);
        vkCmdEndRendering(R.cmd);
        R.pipe_bound = NULL; R.dyn_dirty = 1; R.dyn3_dirty = 1;
        dsh_forget();
        hdr_shot_copy(index);
    } else {                                       /* no pipeline: this frame black, the next swapchain SDR (hdr_mode_want) */
        VkClearColorValue z;
        VkImageSubresourceRange sr = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        memset(&z, 0, sizeof z); z.float32[3] = 1.0f;
        g_hdr.broken = 1;
        image_barrier(V.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdClearColorImage(R.cmd, V.images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &z, 1, &sr);
        image_barrier(V.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    image_barrier(V.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}
static void vk_present2(void *arg, int progress);
