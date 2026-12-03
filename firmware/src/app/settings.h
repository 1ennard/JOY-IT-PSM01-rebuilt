/*
 * PSM01-rebuilt firmware - persistent settings / calibration record.
 *
 * The record layout is byte-for-byte compatible with the stock JT-PSM01
 * firmware V1.0.1 (see docs/reverse-engineering.md, "Settings page").  It
 * lives in the last 1 KiB of the AT32F415xC flash (0x0803FC00) and holds
 * the factory calibration, so it must be preserved across firmware changes.
 *
 *   hw[0]        (0x66 << 8) | boot_request         magic + bootloader flag
 *   hw[1..106]   53 little-endian floats, see SETTINGS_FLOAT_ORDER
 *   hw[107]      (language << 8) | theme
 *   hw[108]      (metering << 8) | (brightness << 4) | volume
 *   hw[109]      (factory_mode << 14) | (group << 10)
 *   hw[110..199] unused by the stock firmware, preserved verbatim
 */
#ifndef PSM01_SETTINGS_H
#define PSM01_SETTINGS_H

#include <stdint.h>
#include <stdbool.h>

#define SETTINGS_HALFWORDS     200u
#define SETTINGS_MAGIC         0x66u
#define SETTINGS_FLASH_ADDR    0x0803FC00u
#define SETTINGS_GROUPS        6u

typedef struct {
    float k;   /* slope  */
    float b;   /* offset */
} lin_t;

typedef struct {
    /* --- user protection limits ------------------------------------ */
    float ovp;            /* V  */
    float ocp;            /* A  */
    float opp;            /* W  */
    float otp;            /* degC */
    float lvp;            /* V (input under-voltage) */
    /* --- user set-points ------------------------------------------- */
    float vset;
    float iset;
    /* --- factory calibration --------------------------------------- */
    lin_t cal_aux_a;      /* stock RAM 0x20004404/08, purpose unknown, kept */
    lin_t vin_meas;       /* stock RAM 0x200043FC/00 (not used by stock path) */
    lin_t cal_aux_iset;   /* stock RAM 0x20004414/18, kept verbatim */
    lin_t cal_aux_vset;   /* stock RAM 0x2000440C/10, kept verbatim */
    lin_t vout_meas[3];   /* pin volts -> output volts, by Vset segment */
    lin_t vset_pwm[3];    /* volts -> TMR9 CH1 counts, by Vset segment */
    lin_t iout_meas[3];   /* pin volts -> amps (seg 0/1 used)          */
    lin_t iset_pwm[3];    /* amps -> TMR9 CH2 counts, by Iset segment  */
    float aux_44b0;       /* kept verbatim */
    float aux_44ac;       /* kept verbatim */
    /* --- presets ---------------------------------------------------- */
    float preset_v[SETTINGS_GROUPS];
    float preset_i[SETTINGS_GROUPS];
    /* --- UI / system bytes ----------------------------------------- */
    uint8_t language;     /* 0 = English, 1 = Deutsch                */
    uint8_t theme;        /* 0 = default, 1 = alternative (stock)     */
    uint8_t metering;     /* 0 = off, 1 = on                          */
    uint8_t brightness;   /* 1..14                                     */
    uint8_t volume;       /* 0..14, 0 = mute                           */
    uint8_t factory_mode; /* opaque 2-bit field, preserved            */
    uint8_t group;        /* 0 = none, 1..6 = last recalled preset     */
    uint8_t boot_request; /* 1 = bootloader should enter USB update   */
    /* --- raw image, keeps unknown halfwords intact ------------------ */
    uint16_t raw[SETTINGS_HALFWORDS];
} psm_settings_t;

/* Fill with the stock firmware's built-in defaults (incl. calibration). */
void settings_defaults(psm_settings_t *s);

/* Decode a 200-halfword record.  Returns false if the magic is missing,
 * in which case *s is filled with defaults (raw[] keeps the input). */
bool settings_decode(psm_settings_t *s, const uint16_t *hw);

/* Encode *s into a 200-halfword record (unknown halfwords from s->raw). */
void settings_encode(const psm_settings_t *s, uint16_t *hw);

/* Range-check user fields, clamping anything out of bounds.  Returns true
 * if something had to be changed. */
bool settings_sanitize(psm_settings_t *s);

/* Hardware limits of the PSM01 (stock firmware values). */
#define PSM_VSET_MAX     30.0f
#define PSM_ISET_MAX      5.1f
#define PSM_OVP_MAX      31.0f
#define PSM_OCP_MAX       5.1f
#define PSM_OPP_MAX     150.0f
#define PSM_OTP_MAX      99.0f
#define PSM_LVP_MIN       5.0f
#define PSM_LVP_MAX      30.0f

#endif
