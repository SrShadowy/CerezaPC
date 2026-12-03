/* graphics.ini as a text file, for the PC settings menu (pcmenu.c) and version updates: gfx_ini_get reads one key as
 * the reader sees it (the last line with the key wins); gfx_ini_write_key rewrites the value of every line with that key
 * and keeps everything else of the file byte for byte (comments, unknown keys, line endings), appends the key when it is
 * missing, and writes through a temporary file; gfx_ini_refresh brings a file up to this version's defaults. */
#include "gfx_options_internal.h"

static int ini_line_split(const char *l, size_t n, size_t *k0, size_t *k1, size_t *vs, size_t *ve) {      /* a key line: l[*k0, *k1) the key, l[*vs, *ve) the value */
    size_t i = 0;
    while (i < n && (l[i] == ' ' || l[i] == '\t')) i++;
    if (i == n || l[i] == ';' || l[i] == '#' || l[i] == '[') return 0;
    *k0 = i;
    while (i < n && l[i] != '=') i++;
    if (i == n) return 0;
    *k1 = i++;
    while (*k1 > *k0 && (l[*k1 - 1] == ' ' || l[*k1 - 1] == '\t')) --*k1;
    while (i < n && (l[i] == ' ' || l[i] == '\t')) i++;
    *vs = i;
    while (n > i && (l[n - 1] == ' ' || l[n - 1] == '\t' || l[n - 1] == '\r' || l[n - 1] == '\n')) n--;
    *ve = n;
    return 1;
}
static int ini_line_kv(const char *l, size_t n, const char *key, size_t *vs, size_t *ve) {      /* l[*vs, *ve): the value */
    size_t k0, k1;
    return ini_line_split(l, n, &k0, &k1, vs, ve) && k1 - k0 == strlen(key) && !_strnicmp(l + k0, key, k1 - k0);
}
static int ini_find(const char *b, size_t len, const char *key, size_t *vs, size_t *ve) {      /* b[*vs, *ve): the value; the last line with the key wins */
    size_t a, z;
    int found = 0;
    for (size_t s = 0; s < len; ) {
        size_t e = s;
        while (e < len && b[e] != '\n') e++;
        if (ini_line_kv(b + s, e - s, key, &a, &z)) { *vs = s + a; *ve = s + z; found = 1; }
        s = e + 1;
    }
    return found;
}
static char *ini_read_all(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    char *b = NULL;
    *len = 0;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n >= 0 && (b = malloc((size_t)n + 1)) != NULL) { *len = fread(b, 1, (size_t)n, f); b[*len] = 0; }
    fclose(f);
    return b;
}
int gfx_ini_get(const char *key, char *out, size_t on) {
    size_t len, vs, ve;
    char *b = ini_read_all(gfx_options()->path, &len);
    int found = b && ini_find(b, len, key, &vs, &ve);
    if (found) { size_t n = ve - vs < on - 1 ? ve - vs : on - 1; memcpy(out, b + vs, n); out[n] = 0; }
    free(b);
    return found;
}
static int ini_write(const char *path, const char *s, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    size_t w = fwrite(s, 1, n, f);
    return !fclose(f) && w == n;
}
/* An update leaves config/ alone (launcher/src/update.cpp), and it is the old launcher that installs it, so the new
 * version's text arrives here: when a comment or a key of the defaults is missing from the file, the file becomes the defaults
 * with the player's values (filling in a key changes nothing: the reader's default for a missing key is the same), then the
 * keys the defaults do not have. Its line endings stay; the old file goes to <file>.bak first. A file that has every line is
 * not touched, so the player's own comments last until a version changes the defaults. 1 = rewritten. */
int gfx_ini_refresh(const char *path) {
    size_t len, tl = strlen(gfx_default_ini), n = 0, k0, k1, vs, ve, fs, fe;
    char *b = ini_read_all(path, &len), *out = b ? malloc(tl + 3 * len + 8) : NULL, key[128], line[512], tmp[MAX_PATH + 8], bak[MAX_PATH + 8];
    const char *nl = b && strstr(b, "\r\n") ? "\r\n" : "\n";
    int stale = 0, tail = 0, ok = 0;
    if (!out) { free(b); return 0; }
    for (const char *t = gfx_default_ini, *e; *t; t = e + 2) {      /* every line of the defaults ends in CRLF */
        e = strchr(t, '\r');
        const char *v = "";
        size_t tn = (size_t)(e - t), vn = 0;
        if (ini_line_split(t, tn, &k0, &k1, &vs, &ve)) {
            snprintf(key, sizeof key, "%.*s", (int)(k1 - k0), t + k0);
            if (ini_find(b, len, key, &fs, &fe)) { v = b + fs; vn = fe - fs; } else { v = t + vs; vn = ve - vs; stale = 1; }
            tn = vs;
        } else if (tn) {
            snprintf(line, sizeof line, "%.*s", (int)tn, t);
            if (!strstr(b, line)) stale = 1;
        }
        n += (size_t)sprintf(out + n, "%.*s%.*s%s", (int)tn, t, (int)vn, v, nl);
    }
    for (size_t s = 0; stale && s < len; ) {
        size_t e = s;
        while (e < len && b[e] != '\n') e++;
        if (ini_line_split(b + s, e - s, &k0, &k1, &vs, &ve)) {
            snprintf(key, sizeof key, "%.*s", (int)(k1 - k0), b + s + k0);
            if (!ini_find(gfx_default_ini, tl, key, &fs, &fe)) n += (size_t)sprintf(out + n, "%s%.*s%s", tail++ ? "" : nl, (int)ve, b + s, nl);
        }
        s = e + 1;
    }
    if (stale) {
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        snprintf(bak, sizeof bak, "%s.bak", path);
        ok = ini_write(bak, b, len) && ini_write(tmp, out, n) && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING);
        if (!ok) DeleteFileA(tmp);
        printf(ok ? "graphics options: %s has this version's comments and keys now, your values kept (the old file: %s)\n"
                  : "graphics options: %s NOT brought up to this version (%s)\n", path, bak);
    }
    free(out);
    free(b);
    return ok;
}
int gfx_ini_write_key(const char *path, const char *key, const char *val) {
    size_t len, vs, ve, vl = strlen(val), done = 0;
    char *b = ini_read_all(path, &len), tmp[MAX_PATH + 8];
    int crlf = !b || strstr(b, "\r\n") != NULL;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) { free(b); return 0; }
    for (size_t s = 0; b && s < len; ) {
        size_t e = s;
        while (e < len && b[e] != '\n') e++;
        if (e < len) e++;                                   /* the line with its newline */
        if (ini_line_kv(b + s, e - s, key, &vs, &ve)) { fwrite(b + s, 1, vs, f); fwrite(val, 1, vl, f); fwrite(b + s + ve, 1, e - s - ve, f); done = 1; }
        else fwrite(b + s, 1, e - s, f);
        s = e;
    }
    if (!done) fprintf(f, "%s%s = %s%s", len && b[len - 1] != '\n' ? (crlf ? "\r\n" : "\n") : "", key, val, crlf ? "\r\n" : "\n");
    free(b);
    if (fclose(f) || !MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) { DeleteFileA(tmp); printf("graphics options: %s = %s NOT written to %s\n", key, val, path); return 0; }
    return 1;
}
