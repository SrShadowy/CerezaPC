/*
 * CerezaPC NVN OpenGL Backend — OpenGL Loader & Function Pointers
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define A5 (c->x[5])
#define A6 (c->x[6])
#define A7 (c->x[7])
#define F0 (c->v[0].f[0])
#define F1 (c->v[1].f[0])
#define F2 (c->v[2].f[0])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define P(a) ((void *)(uintptr_t)(a))

int nvn_pool_range(uint64_t pool, uint64_t *mem, uint64_t *size);     /* nvn_stub.c */
void input_frame_draws(int draws);                                    /* nnhid.c */
void display_pace(void);                                              /* display.c */
int display_wait_refresh(void);                                       /* display.c, P3 round 3: one refresh clock */
void display_before_present(void);
void display_clock_sample(uint64_t index_ptr);                        /* WT_CLOCKSTAT */
static void *volatile g_window_sync;                                  /* the sync object of the last nvnWindowAcquireTexture */
void display_set_interval(int n);
/* V1 (plan\phases\V1_vulkan.md, seam step S0): WT_RENDERER=vk. The render thread then starts nvn_vk.c instead of an
 * OpenGL context and its jobs go through vk_route (end of this file); nothing else in this file changes behaviour. */
int nvn_vk_init(void *hwnd);
void nvn_vk_present_black(void);
void nvn_vk_flush(int finish);
void nvn_vk_shutdown(void);
void nvn_vk_missing(const char *what);
void nvn_vk_report(FILE *out);
static int g_vk;
const RBackend *g_rb = &rb_gl;                 /* seam step S2: chosen once in nvn_gl_start (WT_RENDERER) */
static void vk_shutdown_at_exit(void);

/* ---------------------------------------------------------------- OpenGL beyond 1.1 */
#define GLF(X) \
    X(void, GenProgramsARB, (GLsizei, GLuint *)) \
    X(void, DeleteProgramsARB, (GLsizei, const GLuint *)) \
    X(void, BindProgramARB, (GLenum, GLuint)) \
    X(void, ProgramStringARB, (GLenum, GLenum, GLsizei, const void *)) \
    X(void, GenBuffers, (GLsizei, GLuint *)) \
    X(void, BindBuffer, (GLenum, GLuint)) \
    X(void, BufferData, (GLenum, ptrdiff_t, const void *, GLenum)) \
    X(void, BufferSubData, (GLenum, ptrdiff_t, ptrdiff_t, const void *)) \
    X(void, BindBufferRange, (GLenum, GLuint, GLuint, ptrdiff_t, ptrdiff_t)) \
    X(void, GenFramebuffers, (GLsizei, GLuint *)) \
    X(void, DeleteFramebuffers, (GLsizei, const GLuint *)) \
    X(void, BindFramebuffer, (GLenum, GLuint)) \
    X(void, FramebufferTexture, (GLenum, GLenum, GLuint, GLint)) \
    X(GLenum, CheckFramebufferStatus, (GLenum)) \
    X(void, DrawBuffers, (GLsizei, const GLenum *)) \
    X(void, BlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)) \
    X(void, TexStorage1D, (GLenum, GLsizei, GLenum, GLsizei)) \
    X(void, TexStorage2D, (GLenum, GLsizei, GLenum, GLsizei, GLsizei)) \
    X(void, TexStorage3D, (GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLsizei)) \
    X(void, TexStorage2DMultisample, (GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLboolean)) \
    X(void, TexStorage3DMultisample, (GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLsizei, GLboolean)) \
    X(void, TexSubImage3D, (GLenum, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
    X(void, CompressedTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLsizei, const void *)) \
    X(void, CompressedTexSubImage3D, (GLenum, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei, GLenum, GLsizei, const void *)) \
    X(void, TextureView, (GLuint, GLenum, GLuint, GLenum, GLuint, GLuint, GLuint, GLuint)) \
    X(void, GenSamplers, (GLsizei, GLuint *)) \
    X(void, SamplerParameteri, (GLuint, GLenum, GLint)) \
    X(void, SamplerParameterf, (GLuint, GLenum, GLfloat)) \
    X(void, SamplerParameterfv, (GLuint, GLenum, const GLfloat *)) \
    X(uint64_t, GetTextureSamplerHandleARB, (GLuint, GLuint)) \
    X(uint64_t, GetTextureHandleARB, (GLuint)) \
    X(void, MakeTextureHandleResidentARB, (uint64_t)) \
    X(void, MakeTextureHandleNonResidentARB, (uint64_t)) \
    X(void, VertexAttribFormat, (GLuint, GLint, GLenum, GLboolean, GLuint)) \
    X(void, VertexAttribIFormat, (GLuint, GLint, GLenum, GLuint)) \
    X(void, VertexAttribBinding, (GLuint, GLuint)) \
    X(void, BindVertexBuffer, (GLuint, GLuint, ptrdiff_t, GLsizei)) \
    X(void, VertexBindingDivisor, (GLuint, GLuint)) \
    X(void, EnableVertexAttribArray, (GLuint)) \
    X(void, DisableVertexAttribArray, (GLuint)) \
    X(void, DrawElementsInstancedBaseVertexBaseInstance, (GLenum, GLsizei, GLenum, const void *, GLsizei, GLint, GLuint)) \
    X(void, DrawArraysInstancedBaseInstance, (GLenum, GLint, GLsizei, GLsizei, GLuint)) \
    X(void, BlendFuncSeparatei, (GLuint, GLenum, GLenum, GLenum, GLenum)) \
    X(void, BlendEquationSeparatei, (GLuint, GLenum, GLenum)) \
    X(void, Enablei, (GLenum, GLuint)) \
    X(void, Disablei, (GLenum, GLuint)) \
    X(void, ColorMaski, (GLuint, GLboolean, GLboolean, GLboolean, GLboolean)) \
    X(void, BlendColor, (GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(void, StencilFuncSeparate, (GLenum, GLenum, GLint, GLuint)) \
    X(void, StencilOpSeparate, (GLenum, GLenum, GLenum, GLenum)) \
    X(void, StencilMaskSeparate, (GLenum, GLuint)) \
    X(void, ClearBufferfv, (GLenum, GLint, const GLfloat *)) \
    X(void, ViewportIndexedf, (GLuint, GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(void, ScissorIndexed, (GLuint, GLint, GLint, GLsizei, GLsizei)) \
    X(void, DepthRangeIndexed, (GLuint, GLdouble, GLdouble)) \
    X(void, ClipControl, (GLenum, GLenum)) \
    X(void, PrimitiveRestartIndex, (GLuint)) \
    X(void, PatchParameteri, (GLenum, GLint)) \
    X(void, DispatchCompute, (GLuint, GLuint, GLuint)) \
    X(void, CreateBuffers, (GLsizei, GLuint *)) \
    X(void, DeleteBuffers, (GLsizei, const GLuint *)) \
    X(void, NamedBufferData, (GLuint, ptrdiff_t, const void *, GLenum)) \
    X(void, NamedBufferSubData, (GLuint, ptrdiff_t, ptrdiff_t, const void *)) \
    X(void, GetNamedBufferSubData, (GLuint, ptrdiff_t, ptrdiff_t, void *)) \
    X(void, MemoryBarrier, (GLbitfield)) \
    X(void, BindImageTexture, (GLuint, GLuint, GLint, GLboolean, GLint, GLenum, GLenum)) \
    X(void, DebugMessageCallback, (void *, const void *))     X(GLuint, CreateShaderProgramv, (GLenum, GLsizei, const char *const *))     X(void, GenProgramPipelines, (GLsizei, GLuint *))     X(void, BindProgramPipeline, (GLuint))     X(void, UseProgramStages, (GLuint, GLbitfield, GLuint))     X(void, GetProgramiv, (GLuint, GLenum, GLint *))     X(void, GetProgramInfoLog, (GLuint, GLsizei, GLsizei *, char *))     X(void, DeleteProgram, (GLuint))     X(void, ProgramUniform2ui, (GLuint, GLint, GLuint, GLuint))     X(void, PolygonOffsetClamp, (GLfloat, GLfloat, GLfloat))     X(void, ClearBufferiv, (GLenum, GLint, const GLint *))     X(void, ClearBufferuiv, (GLenum, GLint, const GLuint *))     X(void, SampleMaski, (GLuint, GLbitfield))     X(void, GetTextureSubImage, (GLuint, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei, GLenum, GLenum, GLsizei, void *))     X(void, GetCompressedTextureSubImage, (GLuint, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei, GLsizei, void *))     X(void, GenQueries, (GLsizei, GLuint *))     X(void, BeginQuery, (GLenum, GLuint))     X(void, EndQuery, (GLenum))     X(void, GetQueryObjectuiv, (GLuint, GLenum, GLuint *))
#define X(ret, name, args) static ret (APIENTRY *gl##name) args;
GLF(X)
#undef X
/* OpenGL entry points that only some NVN features need: looked up without stopping when one is absent (gl_has reports a use). */
#define GLO(X) \
    X(GLuint, CreateShader, (GLenum)) \
    X(void, ShaderSource, (GLuint, GLsizei, const char *const *, const GLint *)) \
    X(void, CompileShader, (GLuint)) \
    X(void, GetShaderiv, (GLuint, GLenum, GLint *)) \
    X(void, AttachShader, (GLuint, GLuint)) \
    X(void, DetachShader, (GLuint, GLuint)) \
    X(void, DeleteShader, (GLuint)) \
    X(GLuint, CreateProgram, (void)) \
    X(void, LinkProgram, (GLuint)) \
    X(void, ProgramParameteri, (GLuint, GLenum, GLint)) \
    X(void, GetProgramBinary, (GLuint, GLsizei, GLsizei *, GLenum *, void *)) \
    X(void, ProgramBinary, (GLuint, GLenum, const void *, GLsizei)) \
    X(void, UseProgram, (GLuint)) \
    X(void, DepthBoundsEXT, (GLdouble, GLdouble)) \
    X(void, ConservativeRasterParameterfNV, (GLenum, GLfloat)) \
    X(void, SubpixelPrecisionBiasNV, (GLuint, GLuint)) \
    X(void, ViewportSwizzleNV, (GLuint, GLenum, GLenum, GLenum, GLenum)) \
    X(void, PatchParameterfv, (GLenum, const GLfloat *)) \
    X(void, TextureBarrier, (void)) \
    X(void, InvalidateFramebuffer, (GLenum, GLsizei, const GLenum *)) \
    X(void, FramebufferTextureLayer, (GLenum, GLenum, GLuint, GLint, GLint)) \
    X(void *, FenceSync, (GLenum, GLbitfield)) \
    X(GLenum, ClientWaitSync, (void *, GLbitfield, uint64_t)) \
    X(void, WaitSync, (void *, GLbitfield, uint64_t)) \
    X(void, DeleteSync, (void *)) \
    X(void, PushDebugGroup, (GLenum, GLuint, GLsizei, const char *)) \
    X(void, PopDebugGroup, (void)) \
    X(void, DebugMessageInsert, (GLenum, GLenum, GLuint, GLenum, GLsizei, const char *)) \
    X(void, ObjectLabel, (GLenum, GLuint, GLsizei, const char *)) \
    X(void, DebugMessageControl, (GLenum, GLenum, GLenum, GLsizei, const GLuint *, GLboolean)) \
    X(void, CoverageModulationNV, (GLenum)) \
    X(void, CoverageModulationTableNV, (GLsizei, const GLfloat *)) \
    X(void, FragmentCoverageColorNV, (GLuint)) \
    X(void, RasterSamplesEXT, (GLuint, GLboolean)) \
    X(void, FramebufferParameteri, (GLenum, GLenum, GLint)) \
    X(void, FramebufferSampleLocationsfvNV, (GLenum, GLuint, GLsizei, const GLfloat *)) \
    X(void, MinSampleShading, (GLfloat)) \
    X(void, GetQueryObjectui64v, (GLuint, GLenum, uint64_t *)) \
    X(GLenum, GetGraphicsResetStatus, (void)) \
    X(void, SamplerParameterIiv, (GLuint, GLenum, const GLint *)) \
    X(void, SamplerParameterIuiv, (GLuint, GLenum, const GLuint *)) \
    X(void, BlendParameteriNV, (GLenum, GLint)) \
    X(void, BlendEquationi, (GLuint, GLenum))
#define X(ret, name, args) static ret (APIENTRY *gl##name) args;
GLO(X)
#undef X
static int gl_has_(const void *fn, const char *name) {
    static int nlog;
    if (fn) return 1;
    if (nlog < 30) { nlog++; printf("nvn_gl: this OpenGL driver lacks %s: the NVN feature that needs it has no effect\n", name); fflush(stdout); }
    return 0;
}
#define gl_has(fn, name) gl_has_((const void *)(uintptr_t)(fn), name)

enum {
    GL_VERTEX_PROGRAM_ARB_ = 0x8620, GL_FRAGMENT_PROGRAM_ARB_ = 0x8804, GL_GEOMETRY_PROGRAM_NV_ = 0x8C26,
    GL_TESS_CONTROL_PROGRAM_NV_ = 0x891E, GL_TESS_EVALUATION_PROGRAM_NV_ = 0x891F, GL_COMPUTE_PROGRAM_NV_ = 0x90FB,
    GL_PROGRAM_FORMAT_ASCII_ARB_ = 0x8875, GL_PROGRAM_ERROR_POSITION_ARB_ = 0x864B, GL_PROGRAM_ERROR_STRING_ARB_ = 0x8874,
    GL_MAX_PROGRAM_PARAMETER_BUFFER_BINDINGS_NV_ = 0x8DA0,
    GL_ARRAY_BUFFER_ = 0x8892, GL_ELEMENT_ARRAY_BUFFER_ = 0x8893, GL_STREAM_DRAW_ = 0x88E0, GL_SHADER_STORAGE_BUFFER_ = 0x90D2,
    GL_FRAMEBUFFER_ = 0x8D40, GL_READ_FRAMEBUFFER_ = 0x8CA8, GL_DRAW_FRAMEBUFFER_ = 0x8CA9, GL_COLOR_ATTACHMENT0_ = 0x8CE0,
    GL_DEPTH_ATTACHMENT_ = 0x8D00, GL_STENCIL_ATTACHMENT_ = 0x8D20, GL_DEPTH_STENCIL_ATTACHMENT_ = 0x821A,
    GL_FRAMEBUFFER_COMPLETE_ = 0x8CD5, GL_FRAMEBUFFER_SRGB_ = 0x8DB9,
    GL_TEXTURE_3D_ = 0x806F, GL_TEXTURE_1D_ARRAY_ = 0x8C18, GL_TEXTURE_2D_ARRAY_ = 0x8C1A, GL_TEXTURE_2D_MULTISAMPLE_ = 0x9100,
    GL_TEXTURE_2D_MULTISAMPLE_ARRAY_ = 0x9102, GL_TEXTURE_RECTANGLE_ = 0x84F5, GL_TEXTURE_CUBE_MAP_ = 0x8513,
    GL_TEXTURE_CUBE_MAP_POSITIVE_X_ = 0x8515, GL_TEXTURE_CUBE_MAP_ARRAY_ = 0x9009, GL_TEXTURE_BUFFER_ = 0x8C2A,
    GL_TEXTURE_MAX_LEVEL_ = 0x813D, GL_TEXTURE_SWIZZLE_RGBA_ = 0x8E46, GL_DEPTH_STENCIL_TEXTURE_MODE_ = 0x90EA,
    GL_TEXTURE_WRAP_R_ = 0x8072, GL_TEXTURE_MIN_LOD_ = 0x813A, GL_TEXTURE_MAX_LOD_ = 0x813B, GL_TEXTURE_LOD_BIAS_ = 0x8501,
    GL_TEXTURE_COMPARE_MODE_ = 0x884C, GL_TEXTURE_COMPARE_FUNC_ = 0x884D, GL_COMPARE_REF_TO_TEXTURE_ = 0x884E,
    GL_TEXTURE_MAX_ANISOTROPY_ = 0x84FE, GL_TEXTURE_CUBE_MAP_SEAMLESS_ = 0x884F,
    GL_UPPER_LEFT_ = 0x8CA2, GL_LOWER_LEFT_ = 0x8CA1, GL_ZERO_TO_ONE_ = 0x935F, GL_NEGATIVE_ONE_TO_ONE_ = 0x935E,
    GL_MULTISAMPLE_ = 0x809D, GL_SAMPLE_ALPHA_TO_COVERAGE_ = 0x809E, GL_PRIMITIVE_RESTART_ = 0x8F9D, GL_PATCH_VERTICES_ = 0x8E72,
    GL_DEPTH_CLAMP_ = 0x864F, GL_RASTERIZER_DISCARD_ = 0x8C89, GL_DEBUG_OUTPUT_ = 0x92E0, GL_DEBUG_OUTPUT_SYNCHRONOUS_ = 0x8242,
    GL_BGR_ = 0x80E0, GL_BGRA_ = 0x80E1, GL_UNPACK_ROW_LENGTH_ = 0x0CF2, GL_DEPTH_STENCIL_ = 0x84F9, GL_STENCIL_INDEX_ = 0x1901,
};

