/*
 * Host implementation of hal.h for unit tests and UI previews.
 * Records power-stage calls, captures USB frames, renders the LCD into a
 * 320x240 RGB565 frame buffer.
 */
#include "host_hal.h"
#include <stdio.h>
#include <string.h>

host_state_t H;

uint32_t hal_millis(void) { return H.now; }
void hal_delay_ms(uint32_t ms) { H.now += ms; }

static void log_call(const char *what, int v)
{
    if (H.nlog < HOST_LOG_MAX) {
        snprintf(H.log[H.nlog], sizeof H.log[0], "%s=%d", what, v);
        H.nlog++;
    }
}

void hal_set_vset_pwm(uint16_t c) { H.vset_pwm = c; log_call("vset", c); }
void hal_set_iset_pwm(uint16_t c) { H.iset_pwm = c; log_call("iset", c); }
void hal_stage_enable(bool on)    { H.stage = on;   log_call("stage", on); }
void hal_drive_pwm(uint16_t c)    { H.drive = c;    log_call("drive", c); }
void hal_bias_pwm(uint16_t c)     { H.bias = c;     log_call("bias", c); }
void hal_output_switch(bool on)   { H.out_sw = on;  log_call("outsw", on); }
void hal_backlight(uint8_t l)     { H.backlight = l; }
void hal_buzzer(uint8_t d)        { H.buzzer = d; }
uint8_t hal_keys_raw(void)        { return H.keys; }
int16_t hal_encoder_take(void)    { int16_t e = H.enc; H.enc = 0; return e; }

bool hal_usb_vbus(void) { return H.vbus; }

size_t hal_usb_read(uint8_t *buf, size_t max)
{
    size_t n = H.rx_len - H.rx_pos;
    if (n > max) n = max;
    memcpy(buf, H.rx + H.rx_pos, n);
    H.rx_pos += n;
    return n;
}

bool hal_usb_write(const uint8_t *buf, size_t len)
{
    if (H.tx_len + len > sizeof H.tx) return false;
    memcpy(H.tx + H.tx_len, buf, len);
    H.tx_len += len;
    return true;
}

void hal_settings_read(uint16_t *hw, size_t count) { memcpy(hw, H.flash, count * 2); }
bool hal_settings_write(const uint16_t *hw, size_t count)
{
    memcpy(H.flash, hw, count * 2);
    H.flash_writes++;
    return true;
}

void hal_reset_to_bootloader(void) { H.reset_to_boot++; }

uint32_t psu_lock(void) { return 0; }
void psu_unlock(uint32_t k) { (void)k; }

/* ---- LCD ---- */
static uint16_t wx0, wy0, wx1, wy1, cx, cy;
void hal_lcd_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    wx0 = x0; wy0 = y0; wx1 = x1; wy1 = y1; cx = x0; cy = y0;
}
static void put(uint16_t c)
{
    if (cx < LCD_W && cy < LCD_H) H.fb[cy * LCD_W + cx] = c;
    if (++cx > wx1) { cx = wx0; if (++cy > wy1) cy = wy0; }
}
void hal_lcd_push(const uint16_t *px, size_t n) { while (n--) put(*px++); }
void hal_lcd_fill(uint16_t c, size_t n) { while (n--) put(c); }

void host_reset(void)
{
    memset(&H, 0, sizeof H);
    memset(H.flash, 0xFF, sizeof H.flash);
    H.vbus = true;
}

void host_feed(const uint8_t *d, size_t n)
{
    memcpy(H.rx + H.rx_len, d, n);
    H.rx_len += n;
}

int host_write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", LCD_W, LCD_H);
    for (int i = 0; i < LCD_W * LCD_H; i++) {
        uint16_t c = H.fb[i];
        uint8_t rgb[3] = { (uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    return 0;
}
