/*
 * PSM01-rebuilt firmware - power supply control core.
 * Behaviour mirrors the stock V1.0.1 firmware where it matters for the
 * hardware (sequencing, PWM scaling, sense scaling); see
 * docs/reverse-engineering.md for the original routines each part follows.
 */
#include "psu.h"
#include "hal.h"
#include <math.h>
#include <string.h>

/* ---- constants recovered from the stock image ----------------------- */
#define ADC_VREF          3.3f
#define ADC_FULL          4096.0f
#define VIN_SCALE         14.3f      /* 0x0800d2c4: Vin = Vpin * 14.3     */
#define VSET_SEG1         5.0f       /* 0x20004450 */
#define VSET_SEG2         15.0f      /* 0x20004458 */
#define ISET_SEG1         2.0f       /* 0x20004498 */
#define ISET_SEG2         3.0f       /* 0x200044a0 */
#define IOUT_SEG_PIN      0.5958f    /* 0x0800c538 */
#define MODE_CV_PIN       2.8f       /* 0x08011214: PB1 > 2.8 V => CV     */
#define VIN_HEADROOM      0.2f       /* Vset <= Vin - 0.2 at switch-on    */
#define OVP_MARGIN        0.0089125f /* 0x0800b9e8 */
#define IOUT_ZERO         0.001f
#define BLANK_MS          800u       /* g_20000318 after output on        */
#define ISET_SETTLE_MS    500u       /* g_2000035c                        */
#define DISCHARGE_DROP    3.0f       /* apply_setpoints: Vnew + 3 < Vold  */
#define NTC_R0            10000.0f
#define NTC_BETA          3950.0f
#define NTC_T0            298.15f
#define NTC_OFFSET_K      272.65f    /* stock result is +0.5 K vs 273.15  */
#define TRIP_BLOCKS       3u         /* consecutive 2 ms blocks to trip   */
#define REP_BLOCKS        25u        /* 50 ms: ignore CC-loop overshoot   */

/* ---- moving average over raw block sums ------------------------------ */
static void ma_init(psu_ma_t *m, uint16_t len)
{
    memset(m, 0, sizeof *m);
    m->len = len > PSU_SLOW_WIN ? PSU_SLOW_WIN : len;
}

static void ma_push(psu_ma_t *m, uint16_t v)
{
    if (m->n < m->len) {
        m->n++;
    } else {
        m->sum -= m->buf[m->pos];
    }
    m->buf[m->pos] = v;
    m->sum += v;
    m->pos = (uint16_t)((m->pos + 1u) % m->len);
}

/* average pin voltage represented by the filter */
static float ma_pin(const psu_ma_t *m)
{
    if (m->n == 0) return 0.0f;
    float raw = (float)m->sum / (float)(m->n * ADC_SAMPLES_PER_BLOCK);
    return raw * ADC_VREF / ADC_FULL;
}

static float lin(const lin_t *l, float x) { return x * l->k + l->b; }

static uint16_t to_counts(float x)
{
    if (!(x > 0.0f)) return 0;               /* also catches NaN */
    if (x >= (float)HAL_PWM_FULL) return HAL_PWM_FULL;
    return (uint16_t)x;                      /* truncation, like f2uiz */
}

/* stock compares with "<=": a value exactly on a breakpoint uses the lower
 * segment (verified against the original at 2.000 A / 3.000 A) */
static unsigned vseg(float v) { return v <= VSET_SEG1 ? 0u : (v <= VSET_SEG2 ? 1u : 2u); }
static unsigned iseg(float a) { return a <= ISET_SEG1 ? 0u : (a <= ISET_SEG2 ? 1u : 2u); }

uint16_t psu_vset_counts(const psm_settings_t *c, float v)
{
    unsigned seg = vseg(v);
    return to_counts(lin(&c->vset_pwm[seg], v));
}

uint16_t psu_iset_counts(const psm_settings_t *c, float a)
{
    unsigned seg = iseg(a);
    return to_counts(lin(&c->iset_pwm[seg], a));
}

float psu_temp_from_pin(float vpin)
{
    if (vpin <= 0.01f || vpin >= ADC_VREF - 0.01f) return 0.0f;  /* open/short */
    float r = NTC_R0 * vpin / (ADC_VREF - vpin);
    float inv_t = 1.0f / NTC_T0 + logf(r / NTC_R0) / NTC_BETA;
    return 1.0f / inv_t - NTC_OFFSET_K;
}

const char *psu_prot_name(prot_t p)
{
    static const char *const n[] = { "OK", "OVP", "OCP", "OPP", "OTP", "LVP", "REP" };
    return (unsigned)p < sizeof n / sizeof n[0] ? n[p] : "?";
}

/* ---- power stage sequencing (stock output_on / output_off) ----------- */
static void stage_off(psu_t *p)
{
    /* stock output_off(): set_vset_pwm(0 V), set_iset_pwm(0 A) - the latter
     * parks the current DAC at the calibrated 0 A point (~1075 counts) */
    hal_set_vset_pwm(psu_vset_counts(&p->cfg, 0.0f));
    hal_set_iset_pwm(psu_iset_counts(&p->cfg, 0.0f));
    hal_drive_pwm(0);
    hal_stage_enable(false);
    hal_bias_pwm(HAL_BIAS_OFF);
    hal_output_switch(false);
    p->output = false;
    p->dis_state = 0;
    p->mode = MODE_CV;
}

static void apply_setpoints(psu_t *p)
{
    hal_set_vset_pwm(psu_vset_counts(&p->cfg, p->cfg.vset));
    hal_set_iset_pwm(psu_iset_counts(&p->cfg, p->cfg.iset));
    p->applied_vset = p->cfg.vset;
    p->applied_iset = p->cfg.iset;
}

static void trip(psu_t *p, prot_t why)
{
    stage_off(p);
    p->prot = why;
}

void psu_init(psu_t *p, const psm_settings_t *cfg)
{
    memset(p, 0, sizeof *p);
    p->cfg = *cfg;
    settings_sanitize(&p->cfg);
    ma_init(&p->ma_vin, PSU_VIN_WIN);
    ma_init(&p->ma_vout, PSU_SLOW_WIN);
    ma_init(&p->ma_iout, PSU_SLOW_WIN);
    ma_init(&p->ma_temp, PSU_VIN_WIN);
    ma_init(&p->ma_mode, 8);
    ma_init(&p->ma_ifast, PSU_FAST_WIN);
    ma_init(&p->ma_vfast, PSU_FAST_WIN);
    stage_off(p);
}

float psu_vset_limit(const psu_t *p)
{
    float lim = PSM_VSET_MAX;
    if (p->have_data && p->vin > 1.0f) {
        float v = p->vin - VIN_HEADROOM;
        if (v < lim) lim = v;
    }
    return lim < 0.0f ? 0.0f : lim;
}

float psu_iset_limit(const psu_t *p)
{
    (void)p;
    return PSM_ISET_MAX;
}

/* ---- measurements + protections (500 Hz, DMA ISR) -------------------- */
void psu_adc_block(psu_t *p, const uint16_t sum[ADC_NCH])
{
    ma_push(&p->ma_vin,   sum[ADC_VIN]);
    ma_push(&p->ma_vout,  sum[ADC_VOUT]);
    ma_push(&p->ma_iout,  sum[ADC_IOUT]);
    ma_push(&p->ma_temp,  sum[ADC_TEMP]);
    ma_push(&p->ma_mode,  sum[ADC_MODE]);
    ma_push(&p->ma_ifast, sum[ADC_IOUT]);
    ma_push(&p->ma_vfast, sum[ADC_VOUT]);
    p->blocks++;

    const psm_settings_t *c = &p->cfg;
    unsigned vs = vseg(p->cfg.vset);

    p->vin = ma_pin(&p->ma_vin) * VIN_SCALE;

    float v = lin(&c->vout_meas[vs], ma_pin(&p->ma_vout));
    p->vout = v > 0.0f ? v : 0.0f;
    float vf = lin(&c->vout_meas[vs], ma_pin(&p->ma_vfast));
    p->vout_fast = vf > 0.0f ? vf : 0.0f;

    float ipin = ma_pin(&p->ma_iout);
    float i = lin(&c->iout_meas[ipin < IOUT_SEG_PIN ? 0 : 1], ipin);
    float ifast = lin(&c->iout_meas[0], ma_pin(&p->ma_ifast));
    if (!p->output) { i = 0.0f; ifast = 0.0f; }
    p->iout = i < IOUT_ZERO ? 0.0f : i;
    p->iout_fast = ifast < IOUT_ZERO ? 0.0f : ifast;
    p->pout = p->vout * p->iout;
    p->temp = psu_temp_from_pin(ma_pin(&p->ma_temp));
    p->mode = (!p->output || ma_pin(&p->ma_mode) > MODE_CV_PIN) ? MODE_CV : MODE_CC;
    p->have_data = true;

    /* -------- protections -------- */
    if (p->vin < c->lvp && p->ma_vin.n >= PSU_VIN_WIN) {
        if (p->output || p->prot == PROT_OK) trip(p, PROT_LVP);
        return;
    }
    if (p->prot == PROT_LVP && !p->output) p->prot = PROT_OK;   /* auto-clear */

    if (!p->output) { p->ovp_n = p->ocp_n = p->opp_n = 0; return; }

    p->ovp_n = (p->vout_fast > c->ovp + OVP_MARGIN) ? (uint8_t)(p->ovp_n + 1) : 0;
    p->ocp_n = (p->iout_fast > c->ocp) ? (uint8_t)(p->ocp_n + 1) : 0;
    p->opp_n = (p->vout_fast * p->iout_fast > c->opp) ? (uint8_t)(p->opp_n + 1) : 0;

    if (p->blank_ms) return;
    if (p->ovp_n >= TRIP_BLOCKS) { trip(p, PROT_OVP); return; }
    if (p->ocp_n >= TRIP_BLOCKS) { trip(p, PROT_OCP); return; }
    if (p->opp_n >= TRIP_BLOCKS) { trip(p, PROT_OPP); return; }
    if (p->temp > c->otp)     { trip(p, PROT_OTP); return; }

    /* REP (stock sub_801aac5): current far above the limit while the
     * current loop claims to regulate means energy is flowing the wrong
     * way / a source is connected to the output. */
    if (!p->iset_settle_ms && p->mode == MODE_CC && c->iset > 0.08f &&
        p->iout_fast > c->iset * (c->iset < 0.5f ? 2.0f : 1.1f)) {
        if (++p->rep_n >= REP_BLOCKS) { trip(p, PROT_REP); return; }
    } else {
        p->rep_n = 0;
    }
    /* back-feed (stock sub_80170c1): Vout > 1.5 x Vset for 300 ms */
    if (p->vout_fast > c->vset * 1.5f && p->vout_fast > c->vset + 1.0f) {
        if (++p->rep_ms >= 150u) { trip(p, PROT_REP); return; }   /* 150 blocks = 300 ms */
    } else {
        p->rep_ms = 0;
    }
}

/* ---- 1 kHz housekeeping (SysTick ISR) --------------------------------- */
void psu_tick_1ms(psu_t *p)
{
    if (p->blank_ms) p->blank_ms--;
    if (p->iset_settle_ms) p->iset_settle_ms--;

    /* stock discharge sequencer (sub_8010e14) */
    if (p->dis_state) {
        if (p->dis_ms) {
            p->dis_ms--;
        } else if (!p->output) {
            p->dis_state = 0;
        } else if (p->dis_state == 1) {
            hal_drive_pwm(HAL_DRIVE_ON);  hal_bias_pwm(HAL_BIAS_ON);
            p->dis_ms = 50;  p->dis_state = 2;
        } else if (p->dis_state == 2) {
            hal_drive_pwm(0);             hal_bias_pwm(HAL_BIAS_OFF);
            p->dis_ms = 100; p->dis_state = 3;
        } else {
            hal_drive_pwm(HAL_DRIVE_ON);  hal_bias_pwm(HAL_BIAS_ON);
            p->dis_state = 0;
        }
    }

    if (p->output && p->cfg.metering) {
        /* integrate in double to keep resolution over long runs */
        if (p->meter_ms == 0) { p->ah_acc = p->ah; p->wh_acc = p->wh; }
        p->ah_acc += (double)p->iout / 3600000.0;
        p->wh_acc += (double)p->pout / 3600000.0;
        p->ah = (float)p->ah_acc;
        p->wh = (float)p->wh_acc;
        p->meter_ms++;
    }
}

/* ---- main-loop API ---------------------------------------------------- */
void psu_set_output(psu_t *p, bool on)
{
    uint32_t k = psu_lock();
    if (!on) {
        stage_off(p);
        psu_unlock(k);
        return;
    }
    if (p->output) { psu_unlock(k); return; }
    if (p->prot == PROT_LVP || (p->have_data && p->vin < p->cfg.lvp)) {
        p->prot = PROT_LVP;
        psu_unlock(k);
        return;
    }
    float lim = psu_vset_limit(p);
    if (p->cfg.vset > lim) p->cfg.vset = lim;
    p->prot = PROT_OK;

    /* stock output_on(): PB11, drive, 1 ms, set-points, bias, PB12 */
    hal_stage_enable(true);
    hal_drive_pwm(HAL_DRIVE_ON);
    psu_unlock(k);
    hal_delay_ms(1);
    k = psu_lock();
    apply_setpoints(p);
    hal_bias_pwm(HAL_BIAS_ON);
    hal_output_switch(true);
    p->output = true;
    p->blank_ms = BLANK_MS;
    p->iset_settle_ms = ISET_SETTLE_MS;
    p->rep_ms = 0;
    p->rep_n = 0;
    psu_unlock(k);
}

void psu_toggle_output(psu_t *p)
{
    psu_set_output(p, !p->output);
}

void psu_set_vset(psu_t *p, float v)
{
    if (!(v >= 0.0f)) v = 0.0f;
    if (v > PSM_VSET_MAX) v = PSM_VSET_MAX;
    uint32_t k = psu_lock();
    float old = p->applied_vset;
    p->cfg.vset = v;
    if (p->output) {
        if (v + DISCHARGE_DROP < old) {
            /* stock: start the discharge sequence on a large step down */
            hal_drive_pwm(0);
            hal_bias_pwm(HAL_BIAS_OFF);
            p->dis_state = 1;
            p->dis_ms = 80;
        }
        hal_set_vset_pwm(psu_vset_counts(&p->cfg, v));
        p->applied_vset = v;
    }
    psu_unlock(k);
}

void psu_set_iset(psu_t *p, float a)
{
    if (!(a >= 0.0f)) a = 0.0f;
    if (a > PSM_ISET_MAX) a = PSM_ISET_MAX;
    uint32_t k = psu_lock();
    p->cfg.iset = a;
    p->iset_settle_ms = ISET_SETTLE_MS;
    if (p->output) {
        hal_set_iset_pwm(psu_iset_counts(&p->cfg, a));
        p->applied_iset = a;
    }
    psu_unlock(k);
}

bool psu_recall_group(psu_t *p, uint8_t group)
{
    if (group < 1 || group > SETTINGS_GROUPS) return false;
    /* stock k2_main_group: pauses the output, loads V/I, clamps V */
    psu_set_output(p, false);
    float v = p->cfg.preset_v[group - 1];
    float lim = psu_vset_limit(p);
    if (v > lim) v = lim;
    psu_set_vset(p, v);
    psu_set_iset(p, p->cfg.preset_i[group - 1]);
    p->cfg.group = group;
    return true;
}

void psu_set_metering(psu_t *p, bool on)
{
    uint32_t k = psu_lock();
    p->cfg.metering = on ? 1 : 0;
    if (!on) { p->ah = 0; p->wh = 0; p->meter_ms = 0; }
    psu_unlock(k);
}

void psu_reset_meter(psu_t *p)
{
    uint32_t k = psu_lock();
    p->ah = 0; p->wh = 0; p->meter_ms = 0;
    psu_unlock(k);
}
