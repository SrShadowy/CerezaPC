/* CerezaPC - Standalone Minimal PNG Writer for Texture Diagnostics
 * Pure C11/POSIX implementation.
 * Budget: <= 120 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "tex_decode.h"

static uint32_t crc_table[256];

static uint32_t crc32_update(uint32_t c, const uint8_t *p, size_t n) {
    if (!crc_table[1]) {
        for (uint32_t k = 0; k < 256; k++) {
            uint32_t v = k;
            for (uint32_t j = 0; j < 8; j++) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            crc_table[k] = v;
        }
    }
    for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c;
}

static void png_chunk(FILE *fp, const char *type, const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    uint32_t crc = 0xFFFFFFFFu;
    hdr[0] = (uint8_t)(len >> 24);
    hdr[1] = (uint8_t)(len >> 16);
    hdr[2] = (uint8_t)(len >> 8);
    hdr[3] = (uint8_t)len;
    memcpy(hdr + 4, type, 4);
    fwrite(hdr, 1, 8, fp);
    if (len) fwrite(data, 1, len, fp);
    crc = crc32_update(crc, hdr + 4, 4);
    if (len) crc = crc32_update(crc, data, len);
    crc ^= 0xFFFFFFFFu;
    hdr[0] = (uint8_t)(crc >> 24);
    hdr[1] = (uint8_t)(crc >> 16);
    hdr[2] = (uint8_t)(crc >> 8);
    hdr[3] = (uint8_t)crc;
    fwrite(hdr, 1, 4, fp);
}

int tex_write_png(const char *path, const uint8_t *rgba, int w, int h) {
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    size_t rowlen = (size_t)w * 4 + 1, raw_len = rowlen * (size_t)h;
    size_t nblocks = (raw_len + 65534) / 65535, zlen = 2 + raw_len + nblocks * 5 + 4, pos = 0;
    if (nblocks == 0) nblocks = 1;
    uint8_t *z = (uint8_t *)malloc(zlen);
    if (!z) { fclose(fp); return -1; }
    z[pos++] = 0x78;
    z[pos++] = 0x01;
    uint32_t a = 1, b = 0;
    for (int y = 0; y < h; y++) {
        const uint8_t *row = rgba + (size_t)y * w * 4;
        b = (b + a) % 65521;                               /* the row's filter byte (0) is part of the checksummed data */
        for (size_t i = 0; i < (size_t)w * 4; i++) {
            a = (a + row[i]) % 65521;
            b = (b + a) % 65521;
        }
    }
    size_t remaining = raw_len, ry = 0, rx = 0;
    int done = 0;
    while (remaining > 0 || done == 0) {
        size_t len = remaining < 65535 ? remaining : 65535;
        z[pos++] = (uint8_t)(len == remaining ? 1 : 0);
        z[pos++] = (uint8_t)len;
        z[pos++] = (uint8_t)(len >> 8);
        z[pos++] = (uint8_t)~len;
        z[pos++] = (uint8_t)(~len >> 8);
        for (size_t k = 0; k < len; k++) {
            z[pos++] = (rx == 0) ? 0 : rgba[(ry * (size_t)w * 4) + rx - 1];
            if (++rx == rowlen) { rx = 0; ry++; }
        }
        remaining -= len;
        done = 1;
    }
    z[pos++] = (uint8_t)(b >> 8);
    z[pos++] = (uint8_t)b;
    z[pos++] = (uint8_t)(a >> 8);
    z[pos++] = (uint8_t)a;
    fwrite(sig, 1, 8, fp);
    uint8_t ihdr[13];
    ihdr[0] = (uint8_t)(w >> 24);
    ihdr[1] = (uint8_t)(w >> 16);
    ihdr[2] = (uint8_t)(w >> 8);
    ihdr[3] = (uint8_t)w;
    ihdr[4] = (uint8_t)(h >> 24);
    ihdr[5] = (uint8_t)(h >> 16);
    ihdr[6] = (uint8_t)(h >> 8);
    ihdr[7] = (uint8_t)h;
    ihdr[8] = 8;
    ihdr[9] = 6;
    ihdr[10] = 0;
    ihdr[11] = 0;
    ihdr[12] = 0;
    png_chunk(fp, "IHDR", ihdr, 13);
    png_chunk(fp, "IDAT", z, (uint32_t)pos);
    png_chunk(fp, "IEND", NULL, 0);
    free(z);
    fclose(fp);
    return 0;
}
