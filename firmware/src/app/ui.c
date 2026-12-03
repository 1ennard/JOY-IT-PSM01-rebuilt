/*
 * PSM01-rebuilt firmware - on-device user interface (320x240 ST7789).
 *
 *  MAIN   big Vout / Iout / Pout, set-points, status bar, energy meter
 *  MENU   protections, display/sound, metering, language, presets,
 *         firmware update, about
 *  UPDATE shown while handing over to the USB bootloader
 *
 * Keys: MENU opens/closes the menu, SET edits V -> I -> done, LEFT/RIGHT
 * pick the digit, the encoder changes it, GROUP recalls the next preset
 * (long: preset menu), POWER toggles the output (long: key lock).
 */
#include "app.h"
#include "gfx.h"
#include "hal.h"
#include <string.h>
#include <stdio.h>

/* ---- number formatting (no printf float needed) ---------------------- */
static uint32_t pow10u(int n) { uint32_t p = 1; while (n-- > 0) p *= 10u; return p; }

/* zero-padded fixed point: idig integer digits, dec decimals */
static void fmt_fixed(char *out, float v, int idig, int dec)
{
    if (!(v >= 0.0f)) v = 0.0f;
    uint32_t scale = pow10u(dec);
    uint32_t x = (uint32_t)(v * (float)scale + 0.5f);
    uint32_t ip = x / scale, fp = x % scale;
    uint32_t lim = pow10u(idig);
    if (ip >= lim) { ip = lim - 1; fp = scale - 1; }
    int n = 0;
    for (int i = idig - 1; i >= 0; i--) out[n++] = (char)('0' + (ip / pow10u(i)) % 10u);
    if (dec) {
        out[n++] = '.';
        for (int i = dec - 1; i >= 0; i--) out[n++] = (char)('0' + (fp / pow10u(i)) % 10u);
    }
    out[n] = 0;
}

/* space-padded number, width w, dec decimals */
static void fmt_num(char *out, float v, int w, int dec)
{
    char tmp[16];
    bool neg = v < 0.0f;
    if (neg) v = -v;
    fmt_fixed(tmp, v, 4, dec);
    const char *p = tmp;
    while (p[0] == '0' && p[1] && p[1] != '.') p++;   /* strip leading zeros */
    int len = (int)strlen(p) + (neg ? 1 : 0);
    int pad = w - len;
    int n = 0;
    while (pad-- > 0) out[n++] = ' ';
    if (neg) out[n++] = '-';
    strcpy(out + n, p);
}

static void fmt_hms(char *out, uint32_t ms)
{
    uint32_t s = ms / 1000u;
    unsigned h = (unsigned)(s / 3600u), m = (unsigned)((s / 60u) % 60u), sec = (unsigned)(s % 60u);
    if (h > 99) h = 99;
    out[0] = (char)('0' + h / 10); out[1] = (char)('0' + h % 10); out[2] = ':';
    out[3] = (char)('0' + m / 10); out[4] = (char)('0' + m % 10); out[5] = ':';
    out[6] = (char)('0' + sec / 10); out[7] = (char)('0' + sec % 10); out[8] = 0;
}

/* digit cursor helpers for a fixed format with idig integer digits */
static int cursor_char(int c, int idig) { return c < idig ? c : c + 1; }
static float cursor_step(int c, int idig)
{
    int e = idig - 1 - c;
    float s = 1.0f;
    while (e > 0) { s *= 10.0f; e--; }
    while (e < 0) { s /= 10.0f; e++; }
    return s;
}

/* ---- strings ---------------------------------------------------------- */
#define L(a) (a->psu.cfg.language ? 1 : 0)
static const char *tr(const app_t *a, const char *en, const char *de) { return L(a) ? de : en; }

/* ---- field cache: redraw only what changed ---------------------------- */
enum {
    F_VIN, F_TEMP, F_LINK, F_GROUP, F_MODE, F_PROT,
    F_VOUT, F_IOUT, F_POUT, F_VSET, F_ISET, F_OUT,
    F_METER, F_MSG,
    F_MENU_FIRST                       /* menu rows use F_MENU_FIRST + row */
};

static bool changed(app_t *a, int f, const char *s)
{
    if (f >= UI_CACHE_FIELDS) return true;
    if (strncmp(a->ui.cache[f], s, UI_CACHE_LEN - 1) == 0) return false;
    strncpy(a->ui.cache[f], s, UI_CACHE_LEN - 1);
    a->ui.cache[f][UI_CACHE_LEN - 1] = 0;
    return true;
}

void ui_invalidate(app_t *a)
{
    memset(a->ui.cache, 0, sizeof a->ui.cache);
    a->ui.full_redraw = true;
}

void ui_message(app_t *a, const char *msg, uint16_t color, uint32_t ms)
{
    strncpy(a->ui.msg, msg, sizeof a->ui.msg - 1);
    a->ui.msg[sizeof a->ui.msg - 1] = 0;
    a->ui.msg_color = color;
    a->ui.msg_until = ms ? hal_millis() + ms : 0xFFFFFFFFu;
}

void ui_init(app_t *a)
{
    memset(&a->ui, 0, sizeof a->ui);
    a->ui.screen = SCR_MAIN;
    a->ui.cursor = 2;
    ui_invalidate(a);
}

/* ======================================================================
 * MENU model
 * ====================================================================== */
typedef enum { MK_FLOAT, MK_U8, MK_BOOL, MK_LANG, MK_RESET_METER, MK_UPDATE, MK_ABOUT } mkind_t;
typedef enum {
    V_OVP, V_OCP, V_OPP, V_OTP, V_LVP, V_BRIGHT, V_VOLUME, V_METER, V_LANG,
    V_PV1, V_PI1 = V_PV1 + 1, V_PRESET_END = V_PV1 + 2 * SETTINGS_GROUPS,
    V_NONE
} mvar_t;

typedef struct {
    const char *en, *de;
    mkind_t kind;
    uint8_t var;
    int8_t  idig, dec;
    float   min, max;
    const char *unit;
} mitem_t;

static const mitem_t menu[] = {
    { "Over-voltage OVP",  "\x85" "berspannung OVP", MK_FLOAT, V_OVP, 2, 2, 0.0f, PSM_OVP_MAX, "V" },
    { "Over-current OCP",  "\x85" "berstrom OCP",    MK_FLOAT, V_OCP, 1, 3, 0.0f, PSM_OCP_MAX, "A" },
    { "Over-power OPP",    "\x85" "berleistung OPP", MK_FLOAT, V_OPP, 3, 1, 0.0f, PSM_OPP_MAX, "W" },
    { "Over-temp OTP",     "\x85" "bertemp. OTP",    MK_FLOAT, V_OTP, 2, 0, 0.0f, PSM_OTP_MAX, "\x7F" "C" },
    { "Under-volt. in LVP","Unterspannung LVP",      MK_FLOAT, V_LVP, 2, 2, PSM_LVP_MIN, PSM_LVP_MAX, "V" },
    { "Brightness",        "Helligkeit",             MK_U8,    V_BRIGHT, 2, 0, 1, 14, "" },
    { "Volume",            "Lautst\x80rke",          MK_U8,    V_VOLUME, 2, 0, 0, 14, "" },
    { "Energy metering",   "Energiez\x80hler",       MK_BOOL,  V_METER, 0, 0, 0, 1, "" },
    { "Language",          "Sprache",                MK_LANG,  V_LANG, 0, 0, 0, 1, "" },
    { "Reset meter",       "Z\x80hler zur\x82" "cksetzen", MK_RESET_METER, V_NONE, 0, 0, 0, 0, "" },
#define PRESET_ROWS(n) \
    { "Preset " #n " voltage", "Gruppe " #n " Spannung", MK_FLOAT, V_PV1 + 2 * ((n) - 1), 2, 2, 0.0f, PSM_VSET_MAX, "V" }, \
    { "Preset " #n " current", "Gruppe " #n " Strom",    MK_FLOAT, V_PV1 + 2 * ((n) - 1) + 1, 1, 3, 0.0f, PSM_ISET_MAX, "A" }
    PRESET_ROWS(1), PRESET_ROWS(2), PRESET_ROWS(3),
    PRESET_ROWS(4), PRESET_ROWS(5), PRESET_ROWS(6),
    { "Firmware update",   "Firmware-Update",        MK_UPDATE, V_NONE, 0, 0, 0, 0, "" },
    { "About",             "Info",                   MK_ABOUT,  V_NONE, 0, 0, 0, 0, "" },
};
#define MENU_N   ((uint16_t)(sizeof menu / sizeof menu[0]))
#define MENU_ROWS 7
#define MENU_PRESET_FIRST 10u

static float *mvar_f(app_t *a, uint8_t v)
{
    psm_settings_t *c = &a->psu.cfg;
    switch (v) {
    case V_OVP: return &c->ovp;
    case V_OCP: return &c->ocp;
    case V_OPP: return &c->opp;
    case V_OTP: return &c->otp;
    case V_LVP: return &c->lvp;
    default:
        if (v >= V_PV1 && v < V_PRESET_END) {
            unsigned k = (unsigned)(v - V_PV1);
            return (k & 1u) ? &c->preset_i[k / 2] : &c->preset_v[k / 2];
        }
        return NULL;
    }
}

static float mvar_get(app_t *a, const mitem_t *m)
{
    const psm_settings_t *c = &a->psu.cfg;
    switch (m->kind) {
    case MK_FLOAT: { float *p = mvar_f(a, m->var); return p ? *p : 0.0f; }
    case MK_U8:    return (float)(m->var == V_BRIGHT ? c->brightness : c->volume);
    case MK_BOOL:  return (float)c->metering;
    case MK_LANG:  return (float)c->language;
    default:       return 0.0f;
    }
}

static void mvar_set(app_t *a, const mitem_t *m, float v)
{
    if (v < m->min) v = m->min;
    if (v > m->max) v = m->max;
    psm_settings_t *c = &a->psu.cfg;
    uint32_t k;
    switch (m->kind) {
    case MK_FLOAT: {
        float *p = mvar_f(a, m->var);
        if (p) { k = psu_lock(); *p = v; psu_unlock(k); }
        break;
    }
    case MK_U8:
        if (m->var == V_BRIGHT) { c->brightness = (uint8_t)(v + 0.5f); hal_backlight(c->brightness); }
        else                    { c->volume = (uint8_t)(v + 0.5f); }
        break;
    case MK_BOOL: psu_set_metering(&a->psu, v > 0.5f); break;
    case MK_LANG: c->language = v > 0.5f ? 1 : 0; ui_invalidate(a); break;
    default: break;
    }
}

static void mvalue_str(app_t *a, const mitem_t *m, float v, char *out)
{
    switch (m->kind) {
    case MK_FLOAT: fmt_fixed(out, v, m->idig, m->dec); strcat(out, " "); strcat(out, m->unit); break;
    case MK_U8:    fmt_num(out, v, 2, 0); break;
    case MK_BOOL:  strcpy(out, v > 0.5f ? tr(a, "On", "An") : tr(a, "Off", "Aus")); break;
    case MK_LANG:  strcpy(out, v > 0.5f ? "Deutsch" : "English"); break;
    case MK_RESET_METER: strcpy(out, "SET"); break;
    case MK_UPDATE: strcpy(out, tr(a, "hold SET", "SET halten")); break;
    case MK_ABOUT: strcpy(out, FW_VERSION); break;
    }
}

/* ======================================================================
 * Event handling
 * ====================================================================== */
static void main_edit_apply(app_t *a, int dir)
{
    int idig = a->ui.main_edit == EDIT_VSET ? 2 : 1;
    float step = cursor_step(a->ui.cursor, idig) * (float)dir;
    if (a->ui.main_edit == EDIT_VSET) {
        float v = a->psu.cfg.vset + step;
        float lim = psu_vset_limit(&a->psu);
        if (v > lim) v = lim;
        psu_set_vset(&a->psu, v < 0 ? 0 : v);
    } else {
        float i = a->psu.cfg.iset + step;
        if (i > PSM_ISET_MAX) i = PSM_ISET_MAX;
        psu_set_iset(&a->psu, i < 0 ? 0 : i);
    }
}

static void open_menu(app_t *a, uint16_t sel)
{
    a->ui.screen = SCR_MENU;
    a->ui.main_edit = EDIT_NONE;
    a->ui.menu_sel = sel;
    a->ui.menu_top = sel > MENU_ROWS - 1 ? (uint16_t)(sel - (MENU_ROWS - 1)) : 0;
    a->ui.menu_editing = false;
    ui_invalidate(a);
}

static void close_menu(app_t *a)
{
    a->ui.screen = SCR_MAIN;
    a->ui.menu_editing = false;
    ui_invalidate(a);
    app_request_save(a, 500);
}

static void menu_move(app_t *a, int d)
{
    int s = ((int)a->ui.menu_sel + d) % (int)MENU_N;
    if (s < 0) s += MENU_N;
    a->ui.menu_sel = (uint16_t)s;
    if (a->ui.menu_sel < a->ui.menu_top) a->ui.menu_top = a->ui.menu_sel;
    if (a->ui.menu_sel >= a->ui.menu_top + MENU_ROWS) a->ui.menu_top = (uint16_t)(a->ui.menu_sel - MENU_ROWS + 1);
}

static int item_digits(const mitem_t *m) { return m->idig + m->dec; }

static void menu_handle(app_t *a, const input_event_t *ev)
{
    const mitem_t *m = &menu[a->ui.menu_sel];
    if (a->ui.menu_editing) {
        if (ev->enc) {
            float step = m->kind == MK_FLOAT ? cursor_step(a->ui.cursor, m->idig) : 1.0f;
            float v = a->ui.edit_value + step * (float)ev->enc;
            if (v < m->min) v = m->min;
            if (v > m->max) v = m->max;
            a->ui.edit_value = v;
            if (m->kind != MK_FLOAT) mvar_set(a, m, v);     /* live preview */
            return;
        }
        if (ev->key == KEY_LEFT && m->kind == MK_FLOAT && a->ui.cursor > 0) a->ui.cursor--;
        else if (ev->key == KEY_RIGHT && m->kind == MK_FLOAT && a->ui.cursor < item_digits(m) - 1) a->ui.cursor++;
        else if (ev->key == KEY_SET && ev->ev == KEV_SHORT) { mvar_set(a, m, a->ui.edit_value); a->ui.menu_editing = false; }
        else if (ev->key == KEY_MENU && ev->ev == KEV_SHORT) { a->ui.menu_editing = false; }
        return;
    }

    if (ev->enc) { menu_move(a, ev->enc); return; }
    switch (ev->key) {
    case KEY_LEFT:  if (ev->ev != KEV_LONG) menu_move(a, -1); break;
    case KEY_RIGHT: if (ev->ev != KEV_LONG) menu_move(a, +1); break;
    case KEY_MENU:  if (ev->ev == KEV_SHORT) close_menu(a); break;
    case KEY_SET:
        if (m->kind == MK_UPDATE) {
            if (ev->ev == KEV_LONG) app_enter_bootloader(a);
            else ui_message(a, tr(a, "Hold SET to start update", "SET halten f\x82r Update"), C_ORANGE, 2500);
        } else if (ev->ev != KEV_SHORT) {
            break;
        } else if (m->kind == MK_RESET_METER) {
            psu_reset_meter(&a->psu);
            ui_message(a, tr(a, "Meter reset", "Z\x80hler gel\x81scht"), C_GREEN, 1500);
        } else if (m->kind == MK_BOOL || m->kind == MK_LANG) {
            mvar_set(a, m, mvar_get(a, m) > 0.5f ? 0.0f : 1.0f);
        } else if (m->kind != MK_ABOUT) {
            a->ui.menu_editing = true;
            a->ui.edit_value = mvar_get(a, m);
            a->ui.cursor = (int8_t)(m->kind == MK_FLOAT ? (m->idig > 1 ? m->idig - 1 : 0) : 0);
        }
        break;
    default: break;
    }
}

static void main_handle(app_t *a, const input_event_t *ev)
{
    if (ev->enc) {
        if (a->ui.main_edit != EDIT_NONE) main_edit_apply(a, ev->enc);
        return;
    }
    switch (ev->key) {
    case KEY_SET:
        if (ev->ev != KEV_SHORT) break;
        if (a->ui.main_edit == EDIT_NONE)      { a->ui.main_edit = EDIT_VSET; a->ui.cursor = 2; }
        else if (a->ui.main_edit == EDIT_VSET) { a->ui.main_edit = EDIT_ISET; a->ui.cursor = 2; }
        else { a->ui.main_edit = EDIT_NONE; app_request_save(a, 1000); }
        break;
    case KEY_LEFT:
        if (a->ui.main_edit != EDIT_NONE && a->ui.cursor > 0) a->ui.cursor--;
        break;
    case KEY_RIGHT:
        if (a->ui.main_edit != EDIT_NONE && a->ui.cursor < 3) a->ui.cursor++;
        break;
    case KEY_MENU:
        if (ev->ev == KEV_SHORT || ev->ev == KEV_LONG) open_menu(a, 0);
        break;
    case KEY_GROUP:
        if (ev->ev == KEV_SHORT) {
            uint8_t g = (uint8_t)(a->psu.cfg.group % SETTINGS_GROUPS + 1u);
            psu_recall_group(&a->psu, g);
            char m[24];
            snprintf(m, sizeof m, "%s %u", tr(a, "Preset", "Gruppe"), (unsigned)g);
            ui_message(a, m, C_WHITE, 1500);
            app_request_save(a, 2000);
        } else if (ev->ev == KEV_LONG) {
            unsigned g = a->psu.cfg.group ? a->psu.cfg.group : 1u;
            open_menu(a, (uint16_t)(MENU_PRESET_FIRST + 2u * (g - 1u)));
        }
        break;
    default: break;
    }
}

void ui_handle(app_t *a, const input_event_t *ev)
{
    if (a->ui.screen == SCR_UPDATE) return;

    /* POWER works everywhere, even when locked */
    if (ev->key == KEY_POWER) {
        if (ev->ev == KEV_SHORT) {
            psu_toggle_output(&a->psu);
            if (!a->psu.output && a->psu.prot == PROT_LVP)
                ui_message(a, tr(a, "Input voltage too low", "Eingangsspannung zu niedrig"), C_RED, 2500);
        } else if (ev->ev == KEV_LONG) {
            a->locked = !a->locked;
            ui_message(a, a->locked ? tr(a, "Keys locked", "Tasten gesperrt")
                                    : tr(a, "Keys unlocked", "Tasten entsperrt"), C_WHITE, 1500);
        }
        return;
    }
    if (a->locked) {
        if (ev->key != KEY_NONE && ev->ev == KEV_SHORT)
            ui_message(a, tr(a, "Hold POWER to unlock", "POWER halten zum Entsperren"), C_ORANGE, 2000);
        return;
    }
    if (a->ui.screen == SCR_MENU) menu_handle(a, ev);
    else main_handle(a, ev);
}

/* ======================================================================
 * Drawing
 * ====================================================================== */
#define BAR_H     22
#define RIGHT_X   222

static void draw_main_static(app_t *a)
{
    gfx_fill(0, 0, LCD_W, BAR_H, C_PANEL);
    gfx_fill(0, BAR_H, LCD_W, LCD_H - BAR_H, C_BLACK);
    gfx_fill(RIGHT_X - 4, BAR_H + 6, 1, 150, C_DGREY);
    gfx_fill(0, 182, LCD_W, 1, C_DGREY);
    gfx_text(196, 26 + 16, "V", &font_medium, C_VOLT, C_BLACK);
    gfx_text(196, 76 + 16, "A", &font_medium, C_AMP, C_BLACK);
    gfx_text(196, 126 + 16, "W", &font_medium, C_WATT, C_BLACK);
    gfx_text(RIGHT_X + 4, 28, tr(a, "SET", "SOLL"), &font_small, C_GREY, C_BLACK);
}

static void draw_main(app_t *a, uint32_t now)
{
    const psu_t *p = &a->psu;
    char s[48], t[20], key[64];

    if (a->ui.full_redraw) { draw_main_static(a); a->ui.full_redraw = false; }

    /* status bar */
    fmt_num(t, p->vin, 5, 2);
    snprintf(s, sizeof s, "IN %sV", t);
    if (changed(a, F_VIN, s)) gfx_field(4, 2, 90, s, &font_small, C_WHITE, C_PANEL, ALIGN_LEFT);
    fmt_num(t, p->temp, 3, 0);
    snprintf(s, sizeof s, "%s\x7F" "C", t);
    if (changed(a, F_TEMP, s)) gfx_field(98, 2, 54, s, &font_small, p->temp > p->cfg.otp - 10.0f ? C_ORANGE : C_WHITE, C_PANEL, ALIGN_LEFT);
    strcpy(s, a->locked ? (a->proto.online ? "PC LOCK" : "LOCK") : (a->proto.online ? "PC" : (p->cfg.volume ? "" : "MUTE")));
    if (changed(a, F_LINK, s)) gfx_field(154, 2, 66, s, &font_small, C_ORANGE, C_PANEL, ALIGN_LEFT);
    if (p->cfg.group) snprintf(s, sizeof s, "G%u", (unsigned)p->cfg.group); else strcpy(s, "--");
    if (changed(a, F_GROUP, s)) gfx_field(222, 2, 22, s, &font_small, C_WHITE, C_PANEL, ALIGN_LEFT);
    strcpy(s, p->output ? (p->mode == MODE_CC ? "CC" : "CV") : "--");
    if (changed(a, F_MODE, s)) gfx_field(248, 2, 22, s, &font_small, p->mode == MODE_CC && p->output ? C_RED : C_GREEN, C_PANEL, ALIGN_LEFT);
    strcpy(s, psu_prot_name(p->prot));
    if (changed(a, F_PROT, s)) gfx_field(276, 2, 40, s, &font_small, p->prot ? C_RED : C_GREEN, C_PANEL, ALIGN_RIGHT);

    /* readouts */
    fmt_num(s, p->vout, 5, 2);
    if (changed(a, F_VOUT, s)) gfx_field(4, 26, 186, s, &font_large, C_VOLT, C_BLACK, ALIGN_RIGHT);
    fmt_num(s, p->iout, 5, 3);
    if (changed(a, F_IOUT, s)) gfx_field(4, 76, 186, s, &font_large, C_AMP, C_BLACK, ALIGN_RIGHT);
    fmt_num(s, p->pout, 6, 2);
    if (changed(a, F_POUT, s)) gfx_field(4, 126, 186, s, &font_large, C_WATT, C_BLACK, ALIGN_RIGHT);

    /* set-points, with edit cursor */
    fmt_fixed(s, p->cfg.vset, 2, 2);
    snprintf(key, sizeof key, "%s%d", s, a->ui.main_edit == EDIT_VSET ? a->ui.cursor : 9);
    if (changed(a, F_VSET, key)) {
        int hl = a->ui.main_edit == EDIT_VSET ? cursor_char(a->ui.cursor, 2) : -1;
        gfx_field_hl(RIGHT_X + 4, 50, 70, s, &font_medium, C_VOLT, C_BLACK, ALIGN_LEFT, hl, C_SEL);
        gfx_text(RIGHT_X + 76, 58, "V", &font_small, C_VOLT, C_BLACK);
    }
    fmt_fixed(s, p->cfg.iset, 1, 3);
    snprintf(key, sizeof key, "%s%d", s, a->ui.main_edit == EDIT_ISET ? a->ui.cursor : 9);
    if (changed(a, F_ISET, key)) {
        int hl = a->ui.main_edit == EDIT_ISET ? cursor_char(a->ui.cursor, 1) : -1;
        gfx_field_hl(RIGHT_X + 4, 92, 70, s, &font_medium, C_AMP, C_BLACK, ALIGN_LEFT, hl, C_SEL);
        gfx_text(RIGHT_X + 76, 100, "A", &font_small, C_AMP, C_BLACK);
    }
    strcpy(s, p->output ? "ON" : "OFF");
    if (changed(a, F_OUT, s)) {
        uint16_t bg = p->output ? C_GREEN : C_DGREY;
        gfx_fill(RIGHT_X + 4, 134, 90, 40, bg);
        gfx_field(RIGHT_X + 8, 141, 82, s, &font_medium, p->output ? C_BLACK : C_GREY, bg, ALIGN_CENTER);
    }

    /* energy meter */
    if (p->cfg.metering) {
        char ah[12], wh[12], tm[12];
        fmt_num(ah, p->ah, 7, 3);
        fmt_num(wh, p->wh, 7, 3);
        fmt_hms(tm, p->meter_ms);
        snprintf(s, sizeof s, "%sAh %sWh  %s", ah, wh, tm);
    } else {
        strcpy(s, tr(a, "Metering off", "Z\x80hler aus"));
    }
    if (changed(a, F_METER, s)) gfx_field(4, 188, 312, s, &font_small, C_GREY, C_BLACK, ALIGN_LEFT);

    /* message line */
    const char *msg = "";
    uint16_t mc = C_WHITE;
    if (a->ui.msg[0] && (int32_t)(a->ui.msg_until - now) > 0) { msg = a->ui.msg; mc = a->ui.msg_color; }
    else if (p->prot != PROT_OK) {
        msg = p->prot == PROT_LVP ? tr(a, "Input below LVP", "Eingang unter LVP")
                                  : tr(a, "Tripped - press POWER to restart", "Ausgel\x81st - POWER: Neustart");
        mc = C_RED;
    } else if (a->ui.main_edit != EDIT_NONE) {
        msg = tr(a, "Dial:value  </>:digit  SET:next", "Rad:Wert  </>:Stelle  SET:weiter");
        mc = C_GREY;
    }
    snprintf(s, sizeof s, "%.34s", msg);
    if (changed(a, F_MSG, s)) gfx_field(4, 212, 312, s, &font_small, mc, C_BLACK, ALIGN_LEFT);
}

static void draw_menu(app_t *a, uint32_t now)
{
    char s[40];
    if (a->ui.full_redraw) {
        gfx_fill(0, 0, LCD_W, BAR_H, C_PANEL);
        gfx_fill(0, BAR_H, LCD_W, LCD_H - BAR_H, C_BLACK);
        gfx_text(6, 2, tr(a, "MENU", "MEN\x85"), &font_small, C_WHITE, C_PANEL);
        gfx_field(90, 2, 226, tr(a, "MENU: back  SET: edit", "MEN\x85: zur\x82" "ck  SET: \x80ndern"),
                  &font_small, C_GREY, C_PANEL, ALIGN_RIGHT);
        a->ui.full_redraw = false;
    }
    for (int r = 0; r < MENU_ROWS; r++) {
        uint16_t idx = (uint16_t)(a->ui.menu_top + r);
        int y = BAR_H + 6 + r * 26;
        if (idx >= MENU_N) { if (changed(a, F_MENU_FIRST + r, "-")) gfx_fill(0, y - 2, LCD_W, 24, C_BLACK); continue; }
        const mitem_t *m = &menu[idx];
        bool sel = idx == a->ui.menu_sel;
        bool ed = sel && a->ui.menu_editing;
        char v[20];
        mvalue_str(a, m, ed ? a->ui.edit_value : mvar_get(a, m), v);
        snprintf(s, sizeof s, "%u%u%d%s", (unsigned)idx, (unsigned)sel + 2u * ed, ed ? a->ui.cursor : 9, v);
        if (!changed(a, F_MENU_FIRST + r, s)) continue;
        uint16_t bg = sel ? (ed ? C_DGREY : C_SEL) : C_BLACK;
        gfx_fill(0, y - 2, LCD_W, 24, bg);
        gfx_text(8, y + 1, tr(a, m->en, m->de), &font_small, C_WHITE, bg);
        int hl = (ed && m->kind == MK_FLOAT) ? cursor_char(a->ui.cursor, m->idig) : -1;
        gfx_field_hl(196, y + 1, 118, v, &font_small, ed ? C_ORANGE : C_VOLT, bg, ALIGN_RIGHT, hl, C_SEL);
    }
    const char *msg = (a->ui.msg[0] && (int32_t)(a->ui.msg_until - now) > 0) ? a->ui.msg : "";
    snprintf(s, sizeof s, "%.34s", msg);
    if (changed(a, F_MSG, s)) gfx_field(4, LCD_H - 20, 312, s, &font_small, a->ui.msg_color, C_BLACK, ALIGN_LEFT);
}

static void draw_update(app_t *a)
{
    if (!a->ui.full_redraw) return;
    a->ui.full_redraw = false;
    gfx_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    gfx_field(0, 50, LCD_W, "FIRMWARE UPDATE", &font_medium, C_ORANGE, C_BLACK, ALIGN_CENTER);
    gfx_field(0, 100, LCD_W, tr(a, "Restarting into the USB bootloader.", "Neustart in den USB-Bootloader."),
              &font_small, C_WHITE, C_BLACK, ALIGN_CENTER);
    gfx_field(0, 124, LCD_W, tr(a, "Copy the .bin file onto the drive.", ".bin-Datei auf das Laufwerk kopieren."),
              &font_small, C_WHITE, C_BLACK, ALIGN_CENTER);
    gfx_field(0, 190, LCD_W, FW_ID, &font_small, C_GREY, C_BLACK, ALIGN_CENTER);
}

void ui_draw(app_t *a, uint32_t now)
{
    if (a->ui.screen != SCR_UPDATE && !a->ui.full_redraw && (uint32_t)(now - a->ui.last_draw) < 50u)
        return;
    a->ui.last_draw = now;
    switch (a->ui.screen) {
    case SCR_MAIN:   draw_main(a, now); break;
    case SCR_MENU:   draw_menu(a, now); break;
    case SCR_UPDATE: draw_update(a); break;
    }
}
