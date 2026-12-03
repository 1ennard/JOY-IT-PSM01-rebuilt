/*
 * PSM01-rebuilt firmware - PC link protocol implementation.
 */
#include "protocol.h"
#include "hal.h"
#include <string.h>

#define REPORT_FAST_MS  100u
#define REPORT_SLOW_MS  1000u

size_t proto_frame(uint8_t *out, uint8_t cmd, uint8_t item, const void *data, uint8_t len)
{
    uint8_t chk = (uint8_t)(item + len);
    out[0] = PROTO_HDR_DEV;
    out[1] = cmd;
    out[2] = item;
    out[3] = len;
    const uint8_t *d = (const uint8_t *)data;
    for (uint8_t i = 0; i < len; i++) {
        out[4 + i] = d[i];
        chk = (uint8_t)(chk + d[i]);
    }
    out[4 + len] = chk;
    return (size_t)len + 5u;
}

static void send(uint8_t item, const void *data, uint8_t len)
{
    uint8_t f[5 + 255];
    size_t n = proto_frame(f, PROTO_CMD_READ, item, data, len);
    (void)hal_usb_write(f, n);
}

static void send_f(uint8_t item, float v)    { send(item, &v, 4); }
static void send_u8(uint8_t item, uint8_t v) { send(item, &v, 1); }
static void send_str(uint8_t item, const char *s) { send(item, s, (uint8_t)strlen(s)); }

static void put_f(uint8_t *b, size_t *o, float v) { memcpy(b + *o, &v, 4); *o += 4; }

static float max_opp(void)
{
    float m = PSM_OVP_MAX * PSM_OCP_MAX;
    return m < PSM_OPP_MAX ? m : PSM_OPP_MAX;
}

static void send_all(proto_t *pr, const psu_t *p)
{
    uint8_t b[PROTO_ALL_LEN];
    size_t o = 0;
    const psm_settings_t *c = &p->cfg;
    put_f(b, &o, p->vin);
    put_f(b, &o, c->vset);
    put_f(b, &o, c->iset);
    put_f(b, &o, p->vout);
    put_f(b, &o, p->iout);
    put_f(b, &o, p->pout);
    put_f(b, &o, p->temp);
    for (unsigned g = 0; g < SETTINGS_GROUPS; g++) {
        put_f(b, &o, c->preset_v[g]);
        put_f(b, &o, c->preset_i[g]);
    }
    put_f(b, &o, c->ovp);
    put_f(b, &o, c->ocp);
    put_f(b, &o, c->opp);
    put_f(b, &o, c->otp);
    put_f(b, &o, c->lvp);
    b[o++] = c->brightness;
    b[o++] = c->volume;
    b[o++] = c->metering;
    put_f(b, &o, p->ah);
    put_f(b, &o, p->wh);
    b[o++] = p->output ? 1 : 0;
    b[o++] = (uint8_t)p->prot;
    b[o++] = (uint8_t)p->mode;
    b[o++] = pr->address;
    put_f(b, &o, psu_vset_limit(p));
    put_f(b, &o, psu_iset_limit(p));
    put_f(b, &o, PSM_OVP_MAX);
    put_f(b, &o, PSM_OCP_MAX);
    put_f(b, &o, max_opp());
    put_f(b, &o, PSM_OTP_MAX);
    put_f(b, &o, PSM_LVP_MAX);
    send(IT_ALL, b, (uint8_t)o);
}

static void send_vip(const psu_t *p)
{
    float v[3] = { p->vout, p->iout, p->pout };
    send(IT_OUTPUT_VIP, v, sizeof v);
}

static void send_calibration(const psu_t *p)
{
    float v[24];
    unsigned n = 0;
    const psm_settings_t *c = &p->cfg;
    for (unsigned i = 0; i < 3; i++) { v[n++] = c->vout_meas[i].k; v[n++] = c->vout_meas[i].b; }
    for (unsigned i = 0; i < 3; i++) { v[n++] = c->vset_pwm[i].k;  v[n++] = c->vset_pwm[i].b; }
    for (unsigned i = 0; i < 3; i++) { v[n++] = c->iout_meas[i].k; v[n++] = c->iout_meas[i].b; }
    for (unsigned i = 0; i < 3; i++) { v[n++] = c->iset_pwm[i].k;  v[n++] = c->iset_pwm[i].b; }
    send(IT_CALIBRATION, v, sizeof v);
}

static void handle_read(proto_t *pr, psu_t *p, uint8_t item)
{
    const psm_settings_t *c = &p->cfg;
    if (item >= IT_PRESET_FIRST && item <= IT_PRESET_LAST) {
        unsigned k = item - IT_PRESET_FIRST;
        send_f(item, (k & 1u) ? c->preset_i[k / 2] : c->preset_v[k / 2]);
        return;
    }
    switch (item) {
    case IT_VIN:        send_f(item, p->vin); break;
    case IT_VSET:       send_f(item, c->vset); break;
    case IT_ISET:       send_f(item, c->iset); break;
    case IT_OUTPUT_VIP: send_vip(p); break;
    case IT_TEMP:       send_f(item, p->temp); break;
    case IT_OVP:        send_f(item, c->ovp); break;
    case IT_OCP:        send_f(item, c->ocp); break;
    case IT_OPP:        send_f(item, c->opp); break;
    case IT_OTP:        send_f(item, c->otp); break;
    case IT_LVP:        send_f(item, c->lvp); break;
    case IT_BRIGHTNESS: send_u8(item, c->brightness); break;
    case IT_VOLUME:     send_u8(item, c->volume); break;
    case IT_METERING:   send_u8(item, c->metering); break;
    case IT_CAPACITY:   send_f(item, p->ah); break;
    case IT_ENERGY:     send_f(item, p->wh); break;
    case IT_OUTPUT:     send_u8(item, p->output ? 1 : 0); break;
    case IT_PROTECTION: send_u8(item, (uint8_t)p->prot); break;
    case IT_MODE:       send_u8(item, (uint8_t)p->mode); break;
    case IT_MODEL:      send_str(item, FW_MODEL); break;
    case IT_HW_VERSION: send_str(item, FW_HW_VERSION); break;
    case IT_FW_VERSION: send_str(item, FW_VERSION); break;
    case IT_ADDRESS:    send_u8(item, pr->address); break;
    case IT_MAX_V:      send_f(item, psu_vset_limit(p)); break;
    case IT_MAX_I:      send_f(item, psu_iset_limit(p)); break;
    case IT_MAX_OVP:    send_f(item, PSM_OVP_MAX); break;
    case IT_MAX_OCP:    send_f(item, PSM_OCP_MAX); break;
    case IT_MAX_OPP:    send_f(item, max_opp()); break;
    case IT_MAX_OTP:    send_f(item, PSM_OTP_MAX); break;
    case IT_MAX_LVP:    send_f(item, PSM_LVP_MAX); break;
    case IT_FW_ID:      send_str(item, FW_ID); break;
    case IT_CALIBRATION:send_calibration(p); break;
    case IT_ALL:        send_all(pr, p); break;
    default: break;
    }
}

static bool get_value(const uint8_t *d, uint8_t len, float *f, uint8_t *u)
{
    if (len == 4) { memcpy(f, d, 4); *u = d[0]; return *f == *f; }   /* reject NaN */
    if (len == 1) { *u = d[0]; *f = (float)d[0]; return true; }
    return false;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void handle_write(proto_t *pr, psu_t *p, uint8_t item, const uint8_t *d, uint8_t len)
{
    float f;
    uint8_t u;
    if (!get_value(d, len, &f, &u)) return;
    psm_settings_t *c = &p->cfg;
    pr->ui_dirty = true;

    if (item >= IT_PRESET_FIRST && item <= IT_PRESET_LAST) {
        unsigned k = item - IT_PRESET_FIRST;
        if (k & 1u) c->preset_i[k / 2] = clampf(f, 0.0f, PSM_ISET_MAX);
        else        c->preset_v[k / 2] = clampf(f, 0.0f, PSM_VSET_MAX);
        c->group = (uint8_t)(k / 2 + 1);
        return;
    }
    switch (item) {
    case IT_VSET: psu_set_vset(p, f); break;
    case IT_ISET: psu_set_iset(p, f); break;
    case IT_OVP:  c->ovp = clampf(f, 0.0f, PSM_OVP_MAX); break;
    case IT_OCP:  c->ocp = clampf(f, 0.0f, PSM_OCP_MAX); break;
    case IT_OPP:  c->opp = clampf(f, 0.0f, PSM_OPP_MAX); break;
    case IT_OTP:  c->otp = clampf(f, 0.0f, PSM_OTP_MAX); break;
    case IT_LVP:  c->lvp = clampf(f, PSM_LVP_MIN, PSM_LVP_MAX); break;
    case IT_BRIGHTNESS:
        c->brightness = (uint8_t)(u < 1 ? 1 : (u > 14 ? 14 : u));
        hal_backlight(c->brightness);
        break;
    case IT_VOLUME:
        c->volume = (uint8_t)(u > 14 ? 14 : u);
        break;
    case IT_METERING: psu_set_metering(p, u != 0); break;
    case IT_OUTPUT:   psu_set_output(p, u != 0); break;
    default: break;
    }
}

void proto_init(proto_t *pr)
{
    memset(pr, 0, sizeof *pr);
    pr->address = 1;              /* stock default, matches the PC tool */
    pr->last_out = pr->last_prot = pr->last_mode = -1;
}

static proto_evt_t dispatch(proto_t *pr, psu_t *p)
{
    uint8_t cmd  = pr->rx[1];
    uint8_t item = pr->rx[2];
    uint8_t len  = pr->rx[3];
    const uint8_t *d = &pr->rx[4];

    /* stock: everything except the session command needs an open session */
    if (!pr->online && cmd != PROTO_CMD_SESSION) return PROTO_EVT_NONE;

    switch (cmd) {
    case PROTO_CMD_SESSION:
        if (len >= 1 && d[0] == 1) {
            pr->online = true;
            pr->last_out = pr->last_prot = pr->last_mode = -1;
            pr->ui_dirty = true;
        } else if (len >= 1 && d[0] == 0) {
            pr->online = false;
            pr->ui_dirty = true;
            return PROTO_EVT_SAVE;
        }
        break;
    case PROTO_CMD_READ:
        handle_read(pr, p, item);
        break;
    case PROTO_CMD_WRITE:
        handle_write(pr, p, item, d, len);
        break;
    case PROTO_CMD_BOOT:
        if (pr->online && len >= 1 && d[0] != 0)
            return PROTO_EVT_BOOTLOADER;
        break;
    case PROTO_CMD_BAUD:   /* meaningless on USB CDC; stock ignores it too */
    default:
        break;
    }
    return PROTO_EVT_NONE;
}

proto_evt_t proto_rx(proto_t *pr, psu_t *p, const uint8_t *data, size_t n)
{
    proto_evt_t evt = PROTO_EVT_NONE;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = data[i];
        if (pr->rx_len == 0 && b != PROTO_HDR_HOST) {
            pr->frames_bad++;
            continue;                         /* resync on header */
        }
        pr->rx[pr->rx_len++] = b;
        if (pr->rx_len < 4) continue;
        uint16_t need = (uint16_t)(5u + pr->rx[3]);
        if (pr->rx_len < need) continue;

        uint8_t chk = 0;
        for (uint16_t k = 2; k < need - 1u; k++) chk = (uint8_t)(chk + pr->rx[k]);
        if (chk == pr->rx[need - 1u]) {
            pr->frames_ok++;
            proto_evt_t e = dispatch(pr, p);
            if (e != PROTO_EVT_NONE) evt = e;
        } else {
            pr->frames_bad++;
        }
        pr->rx_len = 0;
    }
    return evt;
}

proto_evt_t proto_link_lost(proto_t *pr)
{
    if (!pr->online) return PROTO_EVT_NONE;
    pr->online = false;
    pr->ui_dirty = true;
    return PROTO_EVT_SAVE;
}

void proto_poll(proto_t *pr, psu_t *p, uint32_t now)
{
    if (!pr->online) return;

    if ((int16_t)(p->output ? 1 : 0) != pr->last_out) {
        pr->last_out = p->output ? 1 : 0;
        send_u8(IT_OUTPUT, (uint8_t)pr->last_out);
    }
    if ((int16_t)p->prot != pr->last_prot) {
        pr->last_prot = (int16_t)p->prot;
        send_u8(IT_PROTECTION, (uint8_t)p->prot);
    }
    if ((int16_t)p->mode != pr->last_mode) {
        pr->last_mode = (int16_t)p->mode;
        send_u8(IT_MODE, (uint8_t)p->mode);
    }
    if ((uint32_t)(now - pr->t_fast) >= REPORT_FAST_MS) {
        pr->t_fast = now;
        send_vip(p);
    }
    if ((uint32_t)(now - pr->t_slow) >= REPORT_SLOW_MS) {
        pr->t_slow = now;
        send_f(IT_VIN, p->vin);
        send_f(IT_TEMP, p->temp);
        send_f(IT_MAX_V, psu_vset_limit(p));
        send_f(IT_MAX_I, psu_iset_limit(p));
        if (p->cfg.metering) {
            send_f(IT_CAPACITY, p->ah);
            send_f(IT_ENERGY, p->wh);
        }
    }
}
