/* sdkdata.c — Símbolos de dados exportados do módulo sdk para CerezaPC */
#include "hostrt.h"

static const unsigned char d0[] = {1, 2, 3, 250, 0, 7, 9, 11, 13, 17, 19, 23, 255};
static const unsigned char d1[] = {0, 1, 2, 3, 4, 5, 6, 32};

/* nn::util mathematical and trigonometric constants from sdk.elf */
static const unsigned char d_float_pi[] = {0xdb, 0x0f, 0x49, 0x40};
static const unsigned char d_float_2pi[] = {0xdb, 0x0f, 0xc9, 0x40};
static const unsigned char d_float_pi_div2[] = {0xdb, 0x0f, 0xc9, 0x3f};
static const unsigned char d_float_1_div2pi[] = {0x83, 0xf9, 0x22, 0x3e};
static const unsigned char d_quat_eps[] = {0xac, 0xc5, 0x27, 0x37};
static const unsigned char d_sin_coeffs[] = {
    0x65, 0x6a, 0xd4, 0x32, 0x32, 0x1b, 0x39, 0x36,
    0xbd, 0x0f, 0x50, 0x39, 0x96, 0x88, 0x08, 0x3c,
    0xab, 0xaa, 0x2a, 0x3e
};
static const unsigned char d_cos_coeffs[] = {
    0x6f, 0xb9, 0x8c, 0x34, 0xcf, 0xc9, 0xcf, 0x37,
    0x5d, 0x0a, 0xb6, 0x3a, 0xa8, 0xaa, 0x2a, 0x3d,
    0x00, 0x00, 0x00, 0x3f
};
static const unsigned char d_atan_coeffs[] = {
    0xe0, 0x9e, 0x2a, 0x3b, 0x61, 0x94, 0x77, 0x3c,
    0x35, 0xc0, 0x28, 0x3d, 0x3a, 0x42, 0x97, 0x3d,
    0xc1, 0xe5, 0xd8, 0x3d, 0x26, 0x56, 0x11, 0x3e,
    0x38, 0xb7, 0x4c, 0x3e, 0x56, 0xaa, 0xaa, 0x3e
};

const SdkData sdk_data[] = {
    {"_ZN2nn4util9kFakeDataE", d0, 13},
    {"_ZN2nn3hid6NpadId4FakeE", d1, 8},
    {"_ZN2nn4util6detail7FloatPiE", d_float_pi, 4},
    {"_ZN2nn4util6detail8Float2PiE", d_float_2pi, 4},
    {"_ZN2nn4util6detail15FloatPiDivided2E", d_float_pi_div2, 4},
    {"_ZN2nn4util6detail16Float1Divided2PiE", d_float_1_div2pi, 4},
    {"_ZN2nn4util6detail22FloatQuaternionEpsilonE", d_quat_eps, 4},
    {"_ZN2nn4util6detail15SinCoefficientsE", d_sin_coeffs, 20},
    {"_ZN2nn4util6detail15CosCoefficientsE", d_cos_coeffs, 20},
    {"_ZN2nn4util6detail16AtanCoefficientsE", d_atan_coeffs, 32},
};

const int sdk_data_count = (int)(sizeof(sdk_data) / sizeof(sdk_data[0]));
