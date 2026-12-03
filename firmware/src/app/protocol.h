/*
 * PSM01-rebuilt firmware - PC link protocol (USB CDC).
 *
 * Wire format (docs/protocol.md):
 *   host -> device : F1 <cmd> <item> <len> <data...> <chk>
 *   device -> host : F0 <cmd> <item> <len> <data...> <chk>
 *   chk = (item + len + sum(data)) & 0xFF
 * Floats are IEEE-754 little endian.
 *
 * 100 % compatible with the Joy-IT "JT-PSM01" Windows software; a few
 * read-only items (0xE9, 0xEA) are added for the rebuilt tools.
 */
#ifndef PSM01_PROTOCOL_H
#define PSM01_PROTOCOL_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "psu.h"

#define PROTO_HDR_HOST    0xF1u
#define PROTO_HDR_DEV     0xF0u

#define PROTO_CMD_READ    0xA1u
#define PROTO_CMD_BAUD    0xB0u
#define PROTO_CMD_WRITE   0xB1u
#define PROTO_CMD_BOOT    0xC0u
#define PROTO_CMD_SESSION 0xC1u

enum {
    IT_VIN = 0xC0, IT_VSET, IT_ISET, IT_OUTPUT_VIP, IT_TEMP,
    IT_PRESET_FIRST = 0xC5, IT_PRESET_LAST = 0xD0,
    IT_OVP = 0xD1, IT_OCP, IT_OPP, IT_OTP, IT_LVP,
    IT_BRIGHTNESS = 0xD6, IT_VOLUME, IT_METERING, IT_CAPACITY, IT_ENERGY,
    IT_OUTPUT = 0xDB, IT_PROTECTION, IT_MODE, IT_MODEL, IT_HW_VERSION,
    IT_FW_VERSION = 0xE0, IT_ADDRESS, IT_MAX_V, IT_MAX_I, IT_MAX_OVP,
    IT_MAX_OCP, IT_MAX_OPP, IT_MAX_OTP, IT_MAX_LVP,
    IT_FW_ID = 0xE9,        /* extension: firmware id string          */
    IT_CALIBRATION = 0xEA,  /* extension: 24 calibration floats (r/o) */
    IT_ALL = 0xFF,
};

#define PROTO_ALL_LEN     139u
#define PROTO_RX_MAX      (4u + 255u + 1u)

typedef enum {
    PROTO_EVT_NONE = 0,
    PROTO_EVT_SAVE,            /* persist settings (session ended, ...) */
    PROTO_EVT_BOOTLOADER,      /* host asked for firmware update mode   */
} proto_evt_t;

typedef struct {
    uint8_t  rx[PROTO_RX_MAX];
    uint16_t rx_len;
    bool     online;
    uint8_t  address;
    uint32_t t_fast, t_slow;
    int16_t  last_out, last_prot, last_mode;
    uint32_t frames_ok, frames_bad;
    bool     ui_dirty;          /* UI must refresh set-points etc. */
} proto_t;

void        proto_init(proto_t *pr);
/* feed received bytes; returns an event the main loop must act on */
proto_evt_t proto_rx(proto_t *pr, psu_t *p, const uint8_t *data, size_t n);
/* periodic/unsolicited reports, call from the main loop */
void        proto_poll(proto_t *pr, psu_t *p, uint32_t now_ms);
/* host link lost (cable unplugged) */
proto_evt_t proto_link_lost(proto_t *pr);

/* build one device frame into out (needs 5 + len bytes), returns size */
size_t      proto_frame(uint8_t *out, uint8_t cmd, uint8_t item, const void *data, uint8_t len);

#define FW_MODEL       "JT-PSM01"
#define FW_HW_VERSION  "V1.0"
#define FW_VERSION     "V1.0.0-RB"
#define FW_ID          "PSM01-rebuilt 1.0.0"

#endif
