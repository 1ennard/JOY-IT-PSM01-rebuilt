/*
 * Render the on-device UI with the host HAL into PPM files (converted to
 * PNG by the Makefile).  Used for docs/img and visual review.
 */
#include "host_hal.h"
#include "app.h"
#include <stdio.h>
#include <string.h>

static uint16_t adc_sum(float v) { return (uint16_t)(v / 3.3f * 4096.0f * ADC_SAMPLES_PER_BLOCK + 0.5f); }

static void settle(app_t *a, float vin, float vout, float iout_pin, float mode_pin)
{
    uint16_t s[ADC_NCH] = { adc_sum(vin / 14.3f), adc_sum(vout / 10.9652f), adc_sum(iout_pin), adc_sum(1.12f), adc_sum(mode_pin) };
    for (int i = 0; i < 300; i++) psu_adc_block(&a->psu, s);
}

static void frame(app_t *a, const char *path, int ms)
{
    for (int i = 0; i < ms; i++) { H.now++; app_tick_1ms(a); }
    a->ui.last_draw = 0;
    app_loop(a);
    host_write_ppm(path);
    printf("wrote %s\n", path);
}

static void key(app_t *a, int bit, int hold_ms)
{
    H.keys = (uint8_t)(1u << bit);
    for (int i = 0; i < hold_ms; i += 5) { H.now += 5; app_loop(a); }
    H.keys = 0;
    for (int i = 0; i < 60; i += 5) { H.now += 5; app_loop(a); }
}

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : ".";
    char p[256];
    host_reset();
    app_t *a = &g_app;
    app_init(a);
    a->psu.cfg.vset = 12.0f; a->psu.cfg.iset = 1.5f;
    settle(a, 20.05f, 0.0f, 0.175f, 3.0f);
    snprintf(p, sizeof p, "%s/ui_main_off.ppm", out); frame(a, p, 10);

    psu_set_output(&a->psu, true);
    a->psu.cfg.metering = 1;
    settle(a, 20.05f, 12.0f, 0.70f, 3.0f);
    a->psu.ah_acc = 0.1234; a->psu.wh_acc = 1.481; a->psu.meter_ms = 754000;
    snprintf(p, sizeof p, "%s/ui_main_on.ppm", out); frame(a, p, 1000);

    key(a, 4, 40);                                   /* SET -> edit V */
    key(a, 2, 40);                                   /* LEFT: 1 V digit */
    snprintf(p, sizeof p, "%s/ui_main_edit.ppm", out); frame(a, p, 10);
    key(a, 4, 40); key(a, 4, 40);                    /* -> I -> done */

    settle(a, 20.05f, 9.1f, 0.9648f, 1.0f);          /* CC at 1.5 A */
    snprintf(p, sizeof p, "%s/ui_main_cc.ppm", out); frame(a, p, 300);

    key(a, 0, 40);                                   /* MENU */
    H.enc = 2; H.now += 5; app_loop(a);
    snprintf(p, sizeof p, "%s/ui_menu.ppm", out); frame(a, p, 10);

    a->psu.cfg.language = 1; ui_invalidate(a);
    snprintf(p, sizeof p, "%s/ui_menu_de.ppm", out); frame(a, p, 10);
    a->psu.cfg.language = 0; ui_invalidate(a);
    key(a, 0, 40);                                   /* back */

    psu_set_output(&a->psu, false);
    a->psu.prot = PROT_OCP;
    snprintf(p, sizeof p, "%s/ui_main_ocp.ppm", out); frame(a, p, 10);

    a->ui.screen = SCR_UPDATE; ui_invalidate(a);
    snprintf(p, sizeof p, "%s/ui_update.ppm", out); frame(a, p, 10);
    return 0;
}
