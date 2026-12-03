/*
 * PSM01-rebuilt firmware - front panel input decoding.
 *
 * Key map (recovered from the stock key table at RAM 0x200003A4):
 *   K1 PB3  MENU      K2 PB4  GROUP (presets)   K3 PB5  LEFT
 *   K4 PB13 RIGHT     K5 PB7  SET (V/I edit)     K6 PC15 POWER (output)
 * All keys are active low with internal pull-ups.
 * Encoder: PC13/PC14, two valid transitions per detent.
 */
#ifndef PSM01_INPUT_H
#define PSM01_INPUT_H

#include <stdint.h>
#include <stdbool.h>

typedef enum { KEY_NONE = 0, KEY_MENU, KEY_GROUP, KEY_LEFT, KEY_RIGHT, KEY_SET, KEY_POWER, KEY_COUNT } key_id_t;
typedef enum { KEV_NONE = 0, KEV_SHORT, KEV_LONG, KEV_REPEAT } key_ev_t;

typedef struct {
    key_id_t key;
    key_ev_t ev;
    int16_t  enc;      /* encoder steps, only when key == KEY_NONE */
} input_event_t;

#define INPUT_DEBOUNCE_MS  20u
#define INPUT_LONG_MS      800u
#define INPUT_REPEAT_MS    120u

typedef struct {
    uint8_t  stable;            /* debounced key bits */
    uint8_t  last_raw;
    uint32_t raw_since;
    uint32_t down_since[KEY_COUNT];
    uint32_t last_repeat[KEY_COUNT];
    bool     long_sent[KEY_COUNT];
    input_event_t q[8];
    uint8_t  qh, qt;
} input_t;

void input_init(input_t *in);
/* sample raw key bits (bit n = K(n+1) pressed) and encoder delta */
void input_update(input_t *in, uint8_t raw, int16_t enc, uint32_t now);
bool input_get(input_t *in, input_event_t *ev);

#endif
