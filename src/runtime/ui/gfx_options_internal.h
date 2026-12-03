/* graphics.ini: contract between gfx_options.c (the reader), gfx_options_ini.c (the file editor) and
 * gfx_options_default.c (the default file's text). The public interface is gfx_options.h. */
#ifndef GFX_OPTIONS_INTERNAL_H
#define GFX_OPTIONS_INTERNAL_H

#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx_options.h"

extern const char gfx_default_ini[];              /* gfx_options_default.c: a new file, CRLF line endings */

/* gfx_options_ini.c: rewrite `key` in the file at `path` (every line with it; appended when missing), keeping the rest
 * of the file byte for byte; 0 = not written (said in the log when the file could not be replaced) */
int gfx_ini_write_key(const char *path, const char *key, const char *val);

#endif
