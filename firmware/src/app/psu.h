/*
 * PSM01-rebuilt firmware - power supply control core.
 *
 * Everything that decides what the power stage does lives here: set-point
 * to PWM conversion, output sequencing, measurement scaling, CC/CV
 * detection, protections and energy metering.  It is hardware independent
 * (talks to hal.h only) so it is unit-tested on the host.
 *
 * Concurrency model on the target:
 *   psu_adc_block()  - DMA1 CH1 ISR, 500 Hz
 *   psu_tick_1ms()   - SysTick ISR, 1 kHz (same NVIC priority as DMA)
 *   everything else  - main loop, wrapped in psu_lock()/psu_unlock()
 */
#ifndef PSM01_PSU_H
#define PSM01_PSU_H

#include <stdint.h>
#include <stdbool.h>
#include "settings.h"

typedef enum {
    PROT_OK  = 0,
    PROT_OVP = 1,
    PROT_OCP = 2,
    PROT_OPP = 3,
    PROT_OTP = 4,
    PROT_LVP = 5,   /* "UVP" in the protocol document */
    PROT_REP = 6,
} prot_t;

typedef enum { MODE_CC = 0, MODE_CV = 1 } reg_mode_t;

/* ADC scan order (ADC1 channels 0, 2, 3, 4, 9) */
enum { ADC_VIN = 0, ADC_VOUT, ADC_IOUT, ADC_TEMP, ADC_MODE, ADC_NCH };
#define ADC_SAMPLES_PER_BLOCK 10u      /* 50-entry circular DMA buffer */

#define PSU_VIN_WIN   32u
#define PSU_SLOW_WIN  128u
#define PSU_FAST_WIN  2u

typedef struct {
    uint16_t buf[PSU_SLOW_WIN];
    uint32_t sum;
    uint16_t n, len, pos;
} psu_ma_t;

typedef struct {
    psm_settings_t cfg;

    /* live readings (display/report filtered) */
    float vin, vout, iout, pout, temp;
    float iout_fast;          /* 2-block average for protections */
    float vout_fast;
    reg_mode_t mode;
    bool  output;
    prot_t prot;              /* latched, cleared when output turns on */

    /* metering */
    float ah, wh;
    uint32_t meter_ms;

    /* internals */
    psu_ma_t ma_vin, ma_vout, ma_iout, ma_temp, ma_mode, ma_ifast, ma_vfast;
    float    applied_vset, applied_iset;
    uint32_t blank_ms;        /* protection blanking after output on   */
    uint32_t iset_settle_ms;  /* REP needs a stable Iset               */
    uint32_t rep_ms;
    uint8_t  dis_state;       /* discharge sequencer (stock behaviour)  */
    uint16_t dis_ms;
    bool     have_data;
    uint32_t blocks;
    uint8_t  ovp_n, ocp_n, opp_n, rep_n;
    double   ah_acc, wh_acc;
} psu_t;

void  psu_init(psu_t *p, const psm_settings_t *cfg);

/* ISR entry points */
void  psu_adc_block(psu_t *p, const uint16_t sum[ADC_NCH]);
void  psu_tick_1ms(psu_t *p);

/* main-loop API (takes the lock itself) */
void  psu_set_output(psu_t *p, bool on);
void  psu_toggle_output(psu_t *p);
void  psu_set_vset(psu_t *p, float v);
void  psu_set_iset(psu_t *p, float a);
bool  psu_recall_group(psu_t *p, uint8_t group);   /* 1..6 */
void  psu_set_metering(psu_t *p, bool on);
void  psu_reset_meter(psu_t *p);

/* limits */
float psu_vset_limit(const psu_t *p);   /* min(30, Vin - 0.2) like stock */
float psu_iset_limit(const psu_t *p);

/* conversion helpers (exposed for tests) */
uint16_t psu_vset_counts(const psm_settings_t *c, float v);
uint16_t psu_iset_counts(const psm_settings_t *c, float a);
float    psu_temp_from_pin(float vpin);

/* critical section hooks (target: PRIMASK, host: no-op) */
uint32_t psu_lock(void);
void     psu_unlock(uint32_t key);

const char *psu_prot_name(prot_t p);

#endif
