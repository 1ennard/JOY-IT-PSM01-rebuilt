/*
 * PSM01-rebuilt firmware - settings record codec (stock-compatible).
 */
#include "settings.h"
#include <string.h>

static float f_from_bits(uint32_t u)
{
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static uint32_t bits_from_f(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

/* Bit-exact defaults recovered from the stock firmware (emulated cold boot
 * with an erased settings page). */
void settings_defaults(psm_settings_t *s)
{
    memset(s, 0, sizeof *s);
    s->ovp  = f_from_bits(0x41F00000u);   /* 30.0  */
    s->ocp  = f_from_bits(0x40A33333u);   /*  5.1  */
    s->opp  = f_from_bits(0x43160000u);   /* 150.0 */
    s->otp  = f_from_bits(0x42A00000u);   /* 80.0  */
    s->lvp  = f_from_bits(0x40A00000u);   /*  5.0  */
    s->vset = f_from_bits(0x41200000u);   /* 10.0  */
    s->iset = f_from_bits(0x40A00000u);   /*  5.0  */

    s->cal_aux_a    = (lin_t){ f_from_bits(0x3FE9A882u), f_from_bits(0x3BDCB9AAu) };
    s->vin_meas     = (lin_t){ f_from_bits(0x412FAF16u), f_from_bits(0xBA21BE2Bu) };
    s->cal_aux_iset = (lin_t){ f_from_bits(0x45668A1Fu), f_from_bits(0x44881756u) };
    s->cal_aux_vset = (lin_t){ f_from_bits(0x440A484Fu), f_from_bits(0xC1D95C80u) };

    s->vout_meas[0] = (lin_t){ f_from_bits(0x412F9D5Bu), f_from_bits(0xBC040100u) };
    s->vout_meas[1] = (lin_t){ f_from_bits(0x412F71A8u), f_from_bits(0xBB50C000u) };
    s->vout_meas[2] = (lin_t){ f_from_bits(0x412F6E1Fu), f_from_bits(0xBB035000u) };

    s->vset_pwm[0]  = (lin_t){ f_from_bits(0x440AA1F0u), f_from_bits(0xC227B340u) };
    s->vset_pwm[1]  = (lin_t){ f_from_bits(0x440A97CCu), f_from_bits(0xC2248740u) };
    s->vset_pwm[2]  = (lin_t){ f_from_bits(0x440A910Cu), f_from_bits(0xC21E3300u) };

    s->iout_meas[0] = (lin_t){ f_from_bits(0x3FF33701u), f_from_bits(0xBEAA57D1u) };
    s->iout_meas[1] = (lin_t){ f_from_bits(0x3FF2D759u), f_from_bits(0xBEA93C08u) };
    s->iout_meas[2] = (lin_t){ f_from_bits(0x3FF2ED0Du), f_from_bits(0xBEA9D1A8u) };

    s->iset_pwm[0]  = (lin_t){ f_from_bits(0x455C8C73u), f_from_bits(0x4486779Eu) };
    s->iset_pwm[1]  = (lin_t){ f_from_bits(0x455C9A5Au), f_from_bits(0x4486587Cu) };
    s->iset_pwm[2]  = (lin_t){ f_from_bits(0x455C796Bu), f_from_bits(0x448734A8u) };

    for (unsigned i = 0; i < SETTINGS_GROUPS; i++) {
        s->preset_v[i] = 5.0f;
        s->preset_i[i] = 1.0f;
    }
    s->language   = 0;
    s->theme      = 0;
    s->metering   = 1;
    s->brightness = 10;
    s->volume     = 10;
    s->group      = 1;
}

/* ---- float list in on-flash order -------------------------------------- */

#define FLOAT_SLOTS 53u

static void float_slots(psm_settings_t *s, float *slot[FLOAT_SLOTS])
{
    unsigned n = 0;
    slot[n++] = &s->ovp;  slot[n++] = &s->ocp;  slot[n++] = &s->opp;
    slot[n++] = &s->otp;  slot[n++] = &s->lvp;
    slot[n++] = &s->vset; slot[n++] = &s->iset;
    slot[n++] = &s->cal_aux_a.k;    slot[n++] = &s->cal_aux_a.b;
    slot[n++] = &s->vin_meas.k;     slot[n++] = &s->vin_meas.b;
    slot[n++] = &s->cal_aux_iset.k; slot[n++] = &s->cal_aux_iset.b;
    slot[n++] = &s->cal_aux_vset.k; slot[n++] = &s->cal_aux_vset.b;
    for (unsigned i = 0; i < 3; i++) { slot[n++] = &s->vout_meas[i].k; slot[n++] = &s->vout_meas[i].b; }
    for (unsigned i = 0; i < 3; i++) { slot[n++] = &s->vset_pwm[i].k;  slot[n++] = &s->vset_pwm[i].b;  }
    for (unsigned i = 0; i < 3; i++) { slot[n++] = &s->iout_meas[i].k; slot[n++] = &s->iout_meas[i].b; }
    for (unsigned i = 0; i < 3; i++) { slot[n++] = &s->iset_pwm[i].k;  slot[n++] = &s->iset_pwm[i].b;  }
    slot[n++] = &s->aux_44b0; slot[n++] = &s->aux_44ac;
    for (unsigned i = 0; i < SETTINGS_GROUPS; i++) { slot[n++] = &s->preset_v[i]; slot[n++] = &s->preset_i[i]; }
}

bool settings_decode(psm_settings_t *s, const uint16_t *hw)
{
    uint16_t raw[SETTINGS_HALFWORDS];
    memcpy(raw, hw, sizeof raw);

    if ((raw[0] >> 8) != SETTINGS_MAGIC) {
        settings_defaults(s);
        memcpy(s->raw, raw, sizeof raw);
        /* never inherit garbage into the unknown area of a fresh record */
        for (unsigned i = 0; i < SETTINGS_HALFWORDS; i++)
            if (s->raw[i] == 0xFFFFu) s->raw[i] = 0;
        return false;
    }

    memset(s, 0, sizeof *s);
    memcpy(s->raw, raw, sizeof raw);
    s->boot_request = (uint8_t)(raw[0] & 0xFFu);

    float *slot[FLOAT_SLOTS];
    float_slots(s, slot);
    unsigned idx = 1;
    for (unsigned i = 0; i < FLOAT_SLOTS; i++, idx += 2) {
        uint32_t u = (uint32_t)raw[idx] | ((uint32_t)raw[idx + 1] << 16);
        *slot[i] = f_from_bits(u);
    }
    s->language     = (uint8_t)(raw[idx] >> 8);
    s->theme        = (uint8_t)(raw[idx] & 0xFFu);
    idx++;
    s->metering     = (uint8_t)(raw[idx] >> 8);
    s->brightness   = (uint8_t)((raw[idx] >> 4) & 0x0Fu);
    s->volume       = (uint8_t)(raw[idx] & 0x0Fu);
    idx++;
    s->factory_mode = (uint8_t)((raw[idx] >> 14) & 0x03u);
    s->group        = (uint8_t)((raw[idx] >> 10) & 0x0Fu);
    return true;
}

void settings_encode(const psm_settings_t *src, uint16_t *hw)
{
    psm_settings_t tmp = *src;            /* float_slots needs non-const */
    memcpy(hw, src->raw, SETTINGS_HALFWORDS * sizeof(uint16_t));

    hw[0] = (uint16_t)((SETTINGS_MAGIC << 8) | src->boot_request);
    float *slot[FLOAT_SLOTS];
    float_slots(&tmp, slot);
    unsigned idx = 1;
    for (unsigned i = 0; i < FLOAT_SLOTS; i++, idx += 2) {
        uint32_t u = bits_from_f(*slot[i]);
        hw[idx]     = (uint16_t)(u & 0xFFFFu);
        hw[idx + 1] = (uint16_t)(u >> 16);
    }
    hw[idx++] = (uint16_t)((src->language << 8) | src->theme);
    hw[idx++] = (uint16_t)((src->metering << 8) | ((src->brightness & 0x0F) << 4) | (src->volume & 0x0F));
    hw[idx++] = (uint16_t)(((src->factory_mode & 0x03) << 14) | ((src->group & 0x0F) << 10));
}

static bool clampf(float *v, float lo, float hi, float dflt)
{
    float x = *v;
    if (!(x == x)) { *v = dflt; return true; }          /* NaN */
    if (x < lo) { *v = lo; return true; }
    if (x > hi) { *v = hi; return true; }
    return false;
}

static bool clampu8(uint8_t *v, uint8_t lo, uint8_t hi)
{
    if (*v < lo) { *v = lo; return true; }
    if (*v > hi) { *v = hi; return true; }
    return false;
}

bool settings_sanitize(psm_settings_t *s)
{
    bool c = false;
    c |= clampf(&s->vset, 0.0f, PSM_VSET_MAX, 5.0f);
    c |= clampf(&s->iset, 0.0f, PSM_ISET_MAX, 1.0f);
    c |= clampf(&s->ovp,  0.0f, PSM_OVP_MAX, PSM_OVP_MAX);
    c |= clampf(&s->ocp,  0.0f, PSM_OCP_MAX, PSM_OCP_MAX);
    c |= clampf(&s->opp,  0.0f, PSM_OPP_MAX, PSM_OPP_MAX);
    c |= clampf(&s->otp,  0.0f, PSM_OTP_MAX, 80.0f);
    c |= clampf(&s->lvp,  PSM_LVP_MIN, PSM_LVP_MAX, PSM_LVP_MIN);
    for (unsigned i = 0; i < SETTINGS_GROUPS; i++) {
        c |= clampf(&s->preset_v[i], 0.0f, PSM_VSET_MAX, 5.0f);
        c |= clampf(&s->preset_i[i], 0.0f, PSM_ISET_MAX, 1.0f);
    }
    c |= clampu8(&s->brightness, 1, 14);
    c |= clampu8(&s->volume, 0, 14);
    c |= clampu8(&s->language, 0, 1);
    c |= clampu8(&s->theme, 0, 1);
    c |= clampu8(&s->metering, 0, 1);
    c |= clampu8(&s->group, 0, SETTINGS_GROUPS);
    return c;
}
