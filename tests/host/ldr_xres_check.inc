/* SPDX-License-Identifier: MPL-2.0 */
/* added to fm1-base's loader test by tests/run_tests.sh: every extra region of the package (the plugins
 * installed with the firmware) is in the flash after the install */
static int xres_ok(const uint8_t *lg, uint32_t *n)
{
    uint8_t h[0x400];
    uint32_t i, x[4], k;
    int ok = 1;
    memcpy(h, lg, sizeof h);
    ota_jl_enc(h, 0x40);
    for (i = 0; i < ota_rd16(h + 8); i++)
        ota_jl_enc(h + 0x40 + i * 0x50u, 0x50);
    for (k = 0; ldr_xres_entry(h, k, x); k++)
        ok &= !memcmp(nor + x[2], lg + x[0], x[1]);
    *n = k;
    return ok;
}
