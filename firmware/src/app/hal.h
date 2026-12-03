/*
 * PSM01-rebuilt firmware - hardware abstraction used by the portable
 * application code.  hal_at32.c implements it for the real device;
 * test/host_hal.c implements it for host unit tests and UI previews.
 */
#ifndef PSM01_HAL_H
#define PSM01_HAL_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* ---- time ---------------------------------------------------------- */
uint32_t hal_millis(void);
void     hal_delay_ms(uint32_t ms);

/* ---- power stage (see docs/hardware.md) ----------------------------- *
 * TMR9 CH1 (PB14): voltage set-point PWM-DAC, 0..20000 counts
 * TMR9 CH2 (PB15): current set-point PWM-DAC, 0..20000 counts
 * PB11           : converter enable
 * TMR2 CH2 (PA1) : 400 kHz drive, 180/360 when running, 0 when stopped
 * TMR10 CH1(PB8) : 20 kHz bias PWM, 2491/3600 running, 1800 stopped
 * PB12           : output switch                                        */
#define HAL_PWM_FULL       20000u
#define HAL_DRIVE_ON       180u
#define HAL_BIAS_ON        2491u
#define HAL_BIAS_OFF       1800u

void hal_set_vset_pwm(uint16_t counts);
void hal_set_iset_pwm(uint16_t counts);
void hal_stage_enable(bool on);      /* PB11 */
void hal_drive_pwm(uint16_t counts); /* TMR2 CH2 */
void hal_bias_pwm(uint16_t counts);  /* TMR10 CH1 */
void hal_output_switch(bool on);     /* PB12 */

/* ---- user interface hardware -------------------------------------- */
void hal_backlight(uint8_t level);   /* 0..14, TMR4 CH1 = level*30/500 */
void hal_buzzer(uint8_t duty);       /* TMR4 CH4 counts, 0 = silent    */

/* raw key levels, bit n set = key n+1 pressed (K1..K6) */
uint8_t hal_keys_raw(void);
/* encoder steps accumulated since last call (+ = clockwise) */
int16_t hal_encoder_take(void);

/* ---- host link (USB CDC) ------------------------------------------ */
bool   hal_usb_vbus(void);                  /* PF6 low = cable present */
size_t hal_usb_read(uint8_t *buf, size_t max);
bool   hal_usb_write(const uint8_t *buf, size_t len);

/* ---- settings flash ----------------------------------------------- */
void hal_settings_read(uint16_t *hw, size_t count);
bool hal_settings_write(const uint16_t *hw, size_t count);

/* ---- system ------------------------------------------------------- */
void hal_reset_to_bootloader(void);  /* never returns on target */

/* ---- LCD (ST7789, 320x240 RGB565) ---------------------------------- */
#define LCD_W 320
#define LCD_H 240
void hal_lcd_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
void hal_lcd_push(const uint16_t *px, size_t n);   /* RGB565, native order */
void hal_lcd_fill(uint16_t color, size_t n);

#endif
