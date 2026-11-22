/*
 * CerezaPC NVN OpenGL Backend — Main Orchestrator & Entrypoint
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 300 lines.
 */

#include "nvn_gl/nvn_gl_ctx.h"

#pragma comment(lib, "opengl32.lib")

/* Submodules */
#include "nvn_gl/nvn_gl_loader.c"
#include "nvn_gl/nvn_gl_render_thread.c"
#include "nvn_gl/nvn_gl_perf.c"
#include "nvn_gl/nvn_gl_formats.c"
#include "nvn_gl/nvn_gl_guest_obj.c"
#include "nvn_gl/nvn_gl_tex_layout.c"
#include "nvn_gl/nvn_gl_write_watch.c"
#include "nvn_gl/nvn_gl_tex.c"
#include "nvn_gl/nvn_gl_fbo.c"
#include "nvn_gl/nvn_gl_stream.c"
#include "nvn_gl/nvn_gl_prog.c"
#include "nvn_gl/nvn_gl_shader_cache.c"
#include "nvn_gl/nvn_gl_pairs.c"
#include "nvn_gl/nvn_gl_sync.c"
#include "nvn_gl/nvn_gl_cmd_rec.c"
#include "nvn_gl/nvn_gl_state.c"
#include "nvn_gl/nvn_gl_compute.c"
#include "nvn_gl/nvn_gl_helpers.c"
#include "nvn_gl/nvn_gl_exec_copy.c"
#include "nvn_gl/nvn_gl_exec.c"
#include "nvn_gl/nvn_gl_submit.c"
#include "nvn_gl/nvn_gl_render_loop.c"
#include "nvn_gl/nvn_gl_entry_dev.c"
#include "nvn_gl/nvn_gl_entry_tex.c"
#include "nvn_gl/nvn_gl_entry_cmds.c"
#include "nvn_gl/nvn_gl_entry_queue.c"
#include "nvn_gl/nvn_gl_entry_sync.c"
#include "nvn_gl/nvn_gl_entry_builders.c"
#include "nvn_gl/nvn_gl_tex_prep.c"
#include "nvn_gl/nvn_gl_seam.c"
