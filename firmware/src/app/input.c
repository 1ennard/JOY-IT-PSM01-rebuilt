/*
 * PSM01-rebuilt firmware - front panel input decoding.
 */
#include "input.h"
#include <string.h>

static void push(input_t *in, key_id_t k, key_ev_t e, int16_t enc)
{
    uint8_t next = (uint8_t)((in->qh + 1u) % 8u);
    if (next == in->qt) return;               /* queue full: drop */
    in->q[in->qh].key = k;
    in->q[in->qh].ev = e;
    in->q[in->qh].enc = enc;
    in->qh = next;
}

void input_init(input_t *in)
{
    memset(in, 0, sizeof *in);
}

void input_update(input_t *in, uint8_t raw, int16_t enc, uint32_t now)
{
    if (enc) push(in, KEY_NONE, KEV_NONE, enc);

    if (raw != in->last_raw) {
        in->last_raw = raw;
        in->raw_since = now;
    }
    if ((uint32_t)(now - in->raw_since) >= INPUT_DEBOUNCE_MS && raw != in->stable) {
        uint8_t changed = (uint8_t)(raw ^ in->stable);
        for (int k = 1; k < KEY_COUNT; k++) {
            uint8_t bit = (uint8_t)(1u << (k - 1));
            if (!(changed & bit)) continue;
            if (raw & bit) {                          /* pressed */
                in->down_since[k] = now;
                in->long_sent[k] = false;
            } else if (!in->long_sent[k]) {           /* released early */
                push(in, (key_id_t)k, KEV_SHORT, 0);
            }
        }
        in->stable = raw;
    }

    for (int k = 1; k < KEY_COUNT; k++) {
        uint8_t bit = (uint8_t)(1u << (k - 1));
        if (!(in->stable & bit)) continue;
        uint32_t held = now - in->down_since[k];
        if (!in->long_sent[k] && held >= INPUT_LONG_MS) {
            in->long_sent[k] = true;
            in->last_repeat[k] = now;
            push(in, (key_id_t)k, KEV_LONG, 0);
        } else if (in->long_sent[k] && (uint32_t)(now - in->last_repeat[k]) >= INPUT_REPEAT_MS) {
            in->last_repeat[k] = now;
            push(in, (key_id_t)k, KEV_REPEAT, 0);
        }
    }
}

bool input_get(input_t *in, input_event_t *ev)
{
    if (in->qt == in->qh) return false;
    *ev = in->q[in->qt];
    in->qt = (uint8_t)((in->qt + 1u) % 8u);
    return true;
}
