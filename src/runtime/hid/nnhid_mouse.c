/* CerezaPC nn::hid mouse camera stick subsystem
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 120 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "nnhid_internal.h"

int  nnpad_mouse_cfg(float *sens, int *invert);
void display_mouse_want(int on);
void display_mouse_take(int *dx, int *dy);

static int g_test_mouse_on;
static int g_test_mdx;
static int g_test_mdy;

void nnhid_test_mouse_mode(int on) {
    g_test_mouse_on = on;
    g_test_mdx = 0;
    g_test_mdy = 0;
}

void nnhid_test_mouse(int dx, int dy) {
    g_test_mdx += dx;
    g_test_mdy += dy;
}

int nnhid_mouse_stick(int *ox, int *oy) {
    static struct timespec last;
    static int lx, ly, want = -1;
    float sens = 1.0f;
    int inv = 0;
    int on = nnhid_keyboard_ours() && nnpad_mouse_cfg(&sens, &inv);

    if (want != on) {
        want = on;
        display_mouse_want(on);
    }
    if (!on) {
        last.tv_sec = 0;
        last.tv_nsec = 0;
        return 0;
    }

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double dt = last.tv_sec ? (double)(now.tv_sec - last.tv_sec) + (double)(now.tv_nsec - last.tv_nsec) * 1e-9 : 0.0;
    if (last.tv_sec && dt < 0.004) {
        *ox = lx;
        *oy = ly;
        return 1;
    }

    int dx = 0, dy = 0;
    if (g_test_mouse_on) {
        dx = g_test_mdx;
        dy = g_test_mdy;
        g_test_mdx = 0;
        g_test_mdy = 0;
    } else {
        display_mouse_take(&dx, &dy);
    }
    last = now;

    if (dt <= 0.0 || dt > 0.1) dt = 1.0 / 60.0;
    double kx = (double)dx / dt * (double)sens / 1200.0;
    double ky = -(double)dy / dt * (double)sens / 1200.0;
    if (inv) ky = -ky;

    if (kx > 1.0) kx = 1.0;
    else if (kx < -1.0) kx = -1.0;
    if (ky > 1.0) ky = 1.0;
    else if (ky < -1.0) ky = -1.0;

    lx = (int)(kx * STICK_MAX);
    ly = (int)(ky * STICK_MAX);
    *ox = lx;
    *oy = ly;
    return 1;
}
