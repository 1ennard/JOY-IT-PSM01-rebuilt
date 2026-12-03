/*
 * Host unit tests for the PSM01-rebuilt application layer.
 * Golden data in fixtures/ was produced by executing the stock V1.0.1
 * firmware under emulation (tools/re/make_fixtures.py).
 */
#include "host_hal.h"
#include "app.h"
#include "psu.h"
#include "protocol.h"
#include "settings.h"
#include "input.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { long _a = (long)(a), _b = (long)(b); if (_a == _b) g_pass++; else { g_fail++; printf("  FAIL %s:%d: %s == %s (%ld vs %ld)\n", __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)
#define NEAR(a, b, e) CHECK(fabsf((float)(a) - (float)(b)) <= (e))

static const char *fixdir = "fixtures";

/* ---------------------------------------------------------------- frames */
static void host_frame(uint8_t *f, size_t *n, uint8_t cmd, uint8_t item, const void *d, uint8_t len)
{
    f[0] = 0xF1; f[1] = cmd; f[2] = item; f[3] = len;
    uint8_t chk = (uint8_t)(item + len);
    for (uint8_t i = 0; i < len; i++) { f[4 + i] = ((const uint8_t *)d)[i]; chk = (uint8_t)(chk + f[4 + i]); }
    f[4 + len] = chk;
    *n = (size_t)len + 5u;
}

/* find the first device frame with item `it` in H.tx; returns data ptr */
static const uint8_t *tx_find(uint8_t it, uint8_t *len)
{
    size_t i = 0;
    while (i + 5 <= H.tx_len) {
        if (H.tx[i] != 0xF0) return NULL;
        uint8_t l = H.tx[i + 3];
        uint8_t chk = (uint8_t)(H.tx[i + 2] + l);
        for (uint8_t k = 0; k < l; k++) chk = (uint8_t)(chk + H.tx[i + 4 + k]);
        if (chk != H.tx[i + 4 + l]) return NULL;          /* broken frame */
        if (H.tx[i + 2] == it) { if (len) *len = l; return &H.tx[i + 4]; }
        i += 5u + l;
    }
    return NULL;
}

static float rdf(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

/* ------------------------------------------------------------ settings */
static void test_settings(void)
{
    printf("settings\n");
    char path[256];
    snprintf(path, sizeof path, "%s/stock_default_record.bin", fixdir);
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (!f) return;
    uint16_t stock[SETTINGS_HALFWORDS];
    CHECK_EQ(fread(stock, 2, SETTINGS_HALFWORDS, f), SETTINGS_HALFWORDS);
    fclose(f);

    psm_settings_t s, d;
    CHECK(settings_decode(&s, stock));
    settings_defaults(&d);
    /* every calibration/float field must equal our built-in defaults */
    CHECK(memcmp(&s.vout_meas, &d.vout_meas, sizeof d.vout_meas) == 0);
    CHECK(memcmp(&s.vset_pwm, &d.vset_pwm, sizeof d.vset_pwm) == 0);
    CHECK(memcmp(&s.iout_meas, &d.iout_meas, sizeof d.iout_meas) == 0);
    CHECK(memcmp(&s.iset_pwm, &d.iset_pwm, sizeof d.iset_pwm) == 0);
    CHECK(s.ovp == d.ovp && s.ocp == d.ocp && s.opp == d.opp && s.otp == d.otp && s.lvp == d.lvp);
    CHECK(s.vset == d.vset && s.iset == d.iset);
    CHECK(memcmp(&s.cal_aux_a, &d.cal_aux_a, sizeof(lin_t)) == 0);
    CHECK(memcmp(&s.vin_meas, &d.vin_meas, sizeof(lin_t)) == 0);
    CHECK_EQ(s.brightness, 10);
    CHECK_EQ(s.volume, 10);
    CHECK_EQ(s.metering, 1);
    CHECK_EQ(s.boot_request, 0);

    /* re-encoding must reproduce the stock record bit for bit */
    uint16_t again[SETTINGS_HALFWORDS];
    settings_encode(&s, again);
    CHECK(memcmp(again, stock, sizeof again) == 0);

    /* boot flag lives in the low byte of halfword 0 */
    s.boot_request = 1;
    settings_encode(&s, again);
    CHECK_EQ(again[0], 0x6601);

    /* erased flash -> defaults, flagged invalid */
    uint16_t erased[SETTINGS_HALFWORDS];
    memset(erased, 0xFF, sizeof erased);
    CHECK(!settings_decode(&s, erased));
    CHECK(s.vset_pwm[0].k == d.vset_pwm[0].k);

    /* sanitize clamps garbage */
    s.vset = 99.0f; s.iset = -1.0f; s.brightness = 0; s.volume = 200; s.lvp = 1.0f;
    CHECK(settings_sanitize(&s));
    CHECK(s.vset == PSM_VSET_MAX && s.iset == 0.0f && s.brightness == 1 && s.volume == 14 && s.lvp == PSM_LVP_MIN);
}

/* ------------------------------------------------------- setpoint PWM */
static void test_setpoints(void)
{
    printf("set-point PWM vs stock\n");
    char path[256], line[128];
    snprintf(path, sizeof path, "%s/stock_setpoint_pwm.csv", fixdir);
    FILE *f = fopen(path, "r");
    CHECK(f != NULL);
    if (!f) return;
    psm_settings_t c;
    settings_defaults(&c);
    int rows = 0;
    while (fgets(line, sizeof line, f)) {
        char kind; float v; int counts;
        if (sscanf(line, "%c,%f,%d", &kind, &v, &counts) != 3) continue;
        int got = kind == 'V' ? psu_vset_counts(&c, v) : psu_iset_counts(&c, v);
        if (got != counts) printf("  %c %.3f: got %d, stock %d\n", kind, v, got, counts);
        CHECK_EQ(got, counts);
        rows++;
    }
    fclose(f);
    CHECK(rows > 30);
}

/* ---------------------------------------------------- output sequencing */
static bool log_has_order(const char *const *seq, int n)
{
    int k = 0;
    for (int i = 0; i < H.nlog && k < n; i++)
        if (strcmp(H.log[i], seq[k]) == 0) k++;
    return k == n;
}

static uint16_t adc_sum(float pin_v) { return (uint16_t)(pin_v / 3.3f * 4096.0f * ADC_SAMPLES_PER_BLOCK + 0.5f); }

static void feed_blocks(psu_t *p, float vin, float vout_pin, float iout_pin, float ntc_pin, float mode_pin, int n)
{
    uint16_t s[ADC_NCH] = { adc_sum(vin / 14.3f), adc_sum(vout_pin), adc_sum(iout_pin), adc_sum(ntc_pin), adc_sum(mode_pin) };
    for (int i = 0; i < n; i++) psu_adc_block(p, s);
}

static void ticks(psu_t *p, int ms) { for (int i = 0; i < ms; i++) { H.now++; psu_tick_1ms(p); } }

static void test_psu(void)
{
    printf("psu sequencing / measurement / protections\n");
    host_reset();
    psm_settings_t c;
    settings_defaults(&c);
    c.vset = 12.0f; c.iset = 1.0f;
    psu_t p;
    psu_init(&p, &c);
    CHECK(!H.stage && !H.out_sw && H.vset_pwm == 0 && H.iset_pwm == 1075 && H.bias == HAL_BIAS_OFF);

    feed_blocks(&p, 20.0f, 0.0f, 0.175f, 1.65f, 3.0f, 64);
    NEAR(p.vin, 20.0f, 0.02f);
    NEAR(p.temp, 25.5f, 0.2f);           /* stock adds +0.5 K */

    H.nlog = 0;
    psu_set_output(&p, true);
    const char *on_seq[] = { "stage=1", "drive=180", "vset=6611", "iset=4604", "bias=2491", "outsw=1" };
    CHECK(log_has_order(on_seq, 6));
    CHECK(p.output && H.stage && H.out_sw);

    /* measurement scaling: Vout pin 1.0935 V -> ~12.0 V (segment 1) */
    feed_blocks(&p, 20.0f, 12.0f / 10.9652f, 0.6958f, 1.65f, 3.0f, 200);
    NEAR(p.vout, 12.0f, 0.02f);
    NEAR(p.iout, 0.6958f * 1.8972f - 0.330536f, 0.003f);
    CHECK_EQ(p.mode, MODE_CV);
    feed_blocks(&p, 20.0f, 12.0f / 10.9652f, 0.6958f, 1.65f, 1.0f, 20);
    CHECK_EQ(p.mode, MODE_CC);

    /* Vset clamp to Vin - 0.2 when switching on */
    psu_set_output(&p, false);
    const char *off_seq[] = { "vset=0", "iset=1075", "drive=0", "stage=0", "bias=1800", "outsw=0" };
    CHECK(log_has_order(off_seq, 6));
    psu_set_vset(&p, 25.0f);
    psu_set_output(&p, true);
    NEAR(p.cfg.vset, 19.8f, 0.02f);

    /* OVP: blanking first, then trip within 3 blocks */
    p.cfg.ovp = 15.0f;
    feed_blocks(&p, 20.0f, 16.0f / 10.9644f, 0.3f, 1.65f, 3.0f, 10);
    CHECK(p.output);                       /* still blanked */
    ticks(&p, 800);
    feed_blocks(&p, 20.0f, 16.0f / 10.9644f, 0.3f, 1.65f, 3.0f, 3);
    CHECK(!p.output);
    CHECK_EQ(p.prot, PROT_OVP);
    CHECK(!H.stage && !H.out_sw);

    /* LVP: input under limit refuses output, clears when input recovers */
    psu_init(&p, &c);
    feed_blocks(&p, 4.0f, 0, 0.175f, 1.65f, 3.0f, 64);
    psu_set_output(&p, true);
    CHECK(!p.output);
    CHECK_EQ(p.prot, PROT_LVP);
    feed_blocks(&p, 12.0f, 0, 0.175f, 1.65f, 3.0f, 64);
    CHECK_EQ(p.prot, PROT_OK);

    /* discharge sequence on a large downward step (stock behaviour) */
    psu_init(&p, &c);
    feed_blocks(&p, 20.0f, 0, 0.175f, 1.65f, 3.0f, 64);
    psu_set_output(&p, true);
    psu_set_vset(&p, 2.0f);
    CHECK_EQ(H.drive, 0);
    CHECK_EQ(H.bias, HAL_BIAS_OFF);
    ticks(&p, 81);
    CHECK_EQ(H.drive, HAL_DRIVE_ON);
    ticks(&p, 51);
    CHECK_EQ(H.drive, 0);
    ticks(&p, 101);
    CHECK_EQ(H.drive, HAL_DRIVE_ON);
    CHECK_EQ(H.bias, HAL_BIAS_ON);
    CHECK_EQ(p.dis_state, 0);

    /* REP: a short CC overshoot is ignored, a sustained one trips */
    psu_init(&p, &c);
    feed_blocks(&p, 20.0f, 0, 0.175f, 1.65f, 3.0f, 64);
    psu_set_iset(&p, 1.0f);
    psu_set_output(&p, true);
    ticks(&p, 900);
    float pin13 = (1.3f + 0.332701f) / 1.90012f;           /* 1.3 A > 1.1 x 1.0 A */
    feed_blocks(&p, 20.0f, 5.0f / 10.9652f, pin13, 1.65f, 1.0f, 10);
    feed_blocks(&p, 20.0f, 5.0f / 10.9652f, 0.70f, 1.65f, 1.0f, 5);
    CHECK(p.output);
    feed_blocks(&p, 20.0f, 5.0f / 10.9652f, pin13, 1.65f, 1.0f, 30);
    CHECK(!p.output);
    CHECK_EQ(p.prot, PROT_REP);
    psu_set_output(&p, true);
    feed_blocks(&p, 20.0f, 0, 0.175f, 1.65f, 3.0f, 64);

    /* metering integrates while on */
    psu_set_metering(&p, true);
    feed_blocks(&p, 20.0f, 2.0f / 10.9759f, 1.2f, 1.65f, 3.0f, 200);
    float i = p.iout;
    ticks(&p, 3600);
    NEAR(p.ah, i / 1000.0f, 1e-5f);
}

/* ------------------------------------------------------------ protocol */
static void test_protocol(void)
{
    printf("protocol\n");
    host_reset();
    psm_settings_t c;
    settings_defaults(&c);
    psu_t p;
    psu_init(&p, &c);
    feed_blocks(&p, 20.0f, 0, 0.175f, 1.65f, 3.0f, 64);
    proto_t pr;
    proto_init(&pr);
    uint8_t f[300];
    size_t n;

    /* exact frames sent by the Joy-IT PC software (Command.cs) */
    static const uint8_t online[]  = { 0xF1, 0xC1, 0x00, 0x01, 0x01, 0x02 };
    static const uint8_t baud[]    = { 0xF1, 0xB0, 0x00, 0x01, 0x05, 0x01 };  /* stale checksum bug */
    static const uint8_t model[]   = { 0xF1, 0xA1, 0xDE, 0x01, 0x00, 0xDF };
    static const uint8_t addr[]    = { 0xF1, 0xA1, 0xE1, 0x01, 0x00, 0xE2 };
    static const uint8_t all[]     = { 0xF1, 0xA1, 0xFF, 0x01, 0x00, 0x00 };

    /* like the stock firmware, nothing but C1 is answered before the session opens */
    H.tx_len = 0;
    proto_rx(&pr, &p, model, sizeof model);
    CHECK_EQ(H.tx_len, 0);
    CHECK_EQ(proto_rx(&pr, &p, online, sizeof online), PROTO_EVT_NONE);
    CHECK(pr.online);
    proto_rx(&pr, &p, baud, sizeof baud);
    CHECK_EQ(pr.frames_bad, 1);
    H.tx_len = 0;
    proto_rx(&pr, &p, model, sizeof model);
    uint8_t len;
    const uint8_t *d = tx_find(0xDE, &len);
    CHECK(d && len == 8 && memcmp(d, "JT-PSM01", 8) == 0);
    H.tx_len = 0;
    proto_rx(&pr, &p, addr, sizeof addr);
    d = tx_find(0xE1, &len);
    CHECK(d && len == 1 && d[0] == 1);       /* PC tool expects address 1 */

    H.tx_len = 0;
    proto_rx(&pr, &p, all, sizeof all);
    d = tx_find(0xFF, &len);
    CHECK(d && len == PROTO_ALL_LEN);
    if (d) {
        NEAR(rdf(d + 0), 20.0f, 0.05f);        /* Vin */
        CHECK(rdf(d + 4) == c.vset);
        CHECK(rdf(d + 76) == c.ovp);
        CHECK_EQ(d[96], c.brightness);
        CHECK_EQ(d[110], 1);
        NEAR(rdf(d + 111), 19.8f, 0.05f);      /* max V = Vin - 0.2 */
        NEAR(rdf(d + 115), 5.1f, 1e-6f);
    }

    /* write Vset / Iset / output, split across arbitrary chunks */
    float v = 7.5f;
    host_frame(f, &n, 0xB1, 0xC1, &v, 4);
    proto_rx(&pr, &p, f, 3);
    proto_rx(&pr, &p, f + 3, n - 3);
    CHECK(p.cfg.vset == 7.5f);
    uint8_t one = 1;
    host_frame(f, &n, 0xB1, 0xDB, &one, 1);
    proto_rx(&pr, &p, f, n);
    CHECK(p.output);
    CHECK_EQ(H.vset_pwm, psu_vset_counts(&p.cfg, 7.5f));

    /* preset write selects group, protection write clamps */
    float pv = 3.3f, ovp = 99.0f;
    host_frame(f, &n, 0xB1, 0xC9, &pv, 4);        /* preset 3 voltage */
    proto_rx(&pr, &p, f, n);
    CHECK(p.cfg.preset_v[2] == 3.3f && p.cfg.group == 3);
    host_frame(f, &n, 0xB1, 0xD1, &ovp, 4);
    proto_rx(&pr, &p, f, n);
    CHECK(p.cfg.ovp == PSM_OVP_MAX);

    /* bad checksum ignored, garbage before header skipped */
    host_frame(f, &n, 0xB1, 0xC2, &v, 4);
    f[n - 1] ^= 0x55;
    float before = p.cfg.iset;
    proto_rx(&pr, &p, f, n);
    CHECK(p.cfg.iset == before);
    static const uint8_t junk[] = { 0x00, 0x13, 0x37 };
    proto_rx(&pr, &p, junk, sizeof junk);
    float ia = 0.25f;
    host_frame(f, &n, 0xB1, 0xC2, &ia, 4);
    proto_rx(&pr, &p, f, n);
    CHECK(p.cfg.iset == 0.25f);

    /* periodic reports */
    H.tx_len = 0;
    proto_poll(&pr, &p, 1000);
    CHECK(tx_find(0xC3, &len) && len == 12);
    CHECK(tx_find(0xDB, &len) && len == 1);
    CHECK(tx_find(0xC0, &len) != NULL);

    /* calibration extension */
    H.tx_len = 0;
    host_frame(f, &n, 0xA1, 0xEA, (const uint8_t[]){ 0 }, 1);
    proto_rx(&pr, &p, f, n);
    d = tx_find(0xEA, &len);
    CHECK(d && len == 96 && rdf(d + 24) == c.vset_pwm[0].k);

    /* boot request: only honoured when online */
    static const uint8_t boot[] = { 0xF1, 0xC0, 0x00, 0x01, 0x01, 0x02 };
    CHECK_EQ(proto_rx(&pr, &p, boot, sizeof boot), PROTO_EVT_BOOTLOADER);
    static const uint8_t offline[] = { 0xF1, 0xC1, 0x00, 0x01, 0x00, 0x01 };
    CHECK_EQ(proto_rx(&pr, &p, offline, sizeof offline), PROTO_EVT_SAVE);
    CHECK_EQ(proto_rx(&pr, &p, boot, sizeof boot), PROTO_EVT_NONE);
}

/* --------------------------------------------------------------- input */
static void test_input(void)
{
    printf("input\n");
    input_t in;
    input_init(&in);
    input_event_t ev;
    uint32_t t = 0;
    for (; t < 100; t += 5) input_update(&in, 1u << 5, 0, t);      /* POWER down */
    for (; t < 200; t += 5) input_update(&in, 0, 0, t);            /* released */
    CHECK(input_get(&in, &ev) && ev.key == KEY_POWER && ev.ev == KEV_SHORT);
    CHECK(!input_get(&in, &ev));
    for (; t < 1200; t += 5) input_update(&in, 1u << 0, 0, t);     /* MENU held */
    CHECK(input_get(&in, &ev) && ev.key == KEY_MENU && ev.ev == KEV_LONG);
    for (; t < 1300; t += 5) input_update(&in, 0, 0, t);
    while (input_get(&in, &ev)) CHECK(ev.ev == KEV_REPEAT);          /* no SHORT after LONG */
    input_update(&in, 0, -3, t);
    CHECK(input_get(&in, &ev) && ev.key == KEY_NONE && ev.enc == -3);
    /* bounce shorter than debounce is ignored */
    input_update(&in, 1u << 2, 0, t += 5);
    input_update(&in, 0, 0, t += 5);
    for (int k = 0; k < 10; k++) input_update(&in, 0, 0, t += 5);
    CHECK(!input_get(&in, &ev));
}

/* ------------------------------------------------------ app integration */
static void test_app(void)
{
    printf("app\n");
    host_reset();
    /* stock record with the boot flag set: app must clear it */
    char path[256];
    snprintf(path, sizeof path, "%s/stock_default_record.bin", fixdir);
    FILE *f = fopen(path, "rb");
    if (f) { if (fread(H.flash, 2, SETTINGS_HALFWORDS, f)) {} fclose(f); }
    H.flash[0] = 0x6601;
    app_init(&g_app);
    CHECK(g_app.settings_valid);
    for (int i = 0; i < 400; i++) { H.now++; app_tick_1ms(&g_app); app_loop(&g_app); }
    CHECK_EQ(H.flash[0], 0x6600);
    CHECK_EQ(H.flash_writes, 1);

    /* PC session locks the panel except POWER */
    static const uint8_t online[] = { 0xF1, 0xC1, 0x00, 0x01, 0x01, 0x02 };
    host_feed(online, sizeof online);
    app_loop(&g_app);
    CHECK(g_app.locked);

    /* BOOT command writes the stock flag and resets */
    static const uint8_t boot[] = { 0xF1, 0xC0, 0x00, 0x01, 0x01, 0x02 };
    host_feed(boot, sizeof boot);
    app_loop(&g_app);
    CHECK_EQ(H.reset_to_boot, 1);
    CHECK_EQ(H.flash[0], 0x6601);
    CHECK(!H.stage && !H.out_sw);
}

int main(int argc, char **argv)
{
    if (argc > 1) fixdir = argv[1];
    test_settings();
    test_setpoints();
    test_psu();
    test_protocol();
    test_input();
    test_app();
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
