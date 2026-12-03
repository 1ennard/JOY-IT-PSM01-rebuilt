#ifndef PSM01_HOST_HAL_H
#define PSM01_HOST_HAL_H

#include "hal.h"
#include "settings.h"

#define HOST_LOG_MAX 256

typedef struct {
    uint32_t now;
    uint16_t vset_pwm, iset_pwm, drive, bias;
    bool     stage, out_sw;
    uint8_t  backlight, buzzer, keys;
    int16_t  enc;
    bool     vbus;
    uint8_t  rx[4096]; size_t rx_len, rx_pos;
    uint8_t  tx[8192]; size_t tx_len;
    uint16_t flash[SETTINGS_HALFWORDS];
    int      flash_writes;
    int      reset_to_boot;
    char     log[HOST_LOG_MAX][24];
    int      nlog;
    uint16_t fb[LCD_W * LCD_H];
} host_state_t;

extern host_state_t H;

void host_reset(void);
void host_feed(const uint8_t *d, size_t n);
int  host_write_ppm(const char *path);

#endif
