/*
 * PSM01-rebuilt firmware - application glue: settings persistence, host
 * link, input and UI scheduling.  Portable (hal.h only).
 */
#include "app.h"
#include "hal.h"
#include "gfx.h"
#include <string.h>

app_t g_app;

#define KEY_BEEP_MS   40u
#define PROT_BEEP_MS  600u

void app_beep(app_t *a, uint16_t ms)
{
    if (!a->psu.cfg.volume) return;
    a->beep_ms = ms;
    hal_buzzer((uint8_t)(a->psu.cfg.volume * 5u));     /* stock: vol * 5 / 500 */
}

void app_request_save(app_t *a, uint32_t delay_ms)
{
    a->save_pending = true;
    a->save_at = hal_millis() + delay_ms;
}

bool app_save_now(app_t *a)
{
    static uint16_t hw[SETTINGS_HALFWORDS], cur[SETTINGS_HALFWORDS];
    a->save_pending = false;
    uint32_t k = psu_lock();
    psm_settings_t snap = a->psu.cfg;
    psu_unlock(k);
    settings_encode(&snap, hw);
    hal_settings_read(cur, SETTINGS_HALFWORDS);
    if (memcmp(hw, cur, sizeof hw) == 0) return true;   /* spare the flash */
    bool ok = hal_settings_write(hw, SETTINGS_HALFWORDS);
    if (ok) memcpy(a->psu.cfg.raw, hw, sizeof hw);
    return ok;
}

void app_init(app_t *a)
{
    memset(a, 0, sizeof *a);
    static uint16_t hw[SETTINGS_HALFWORDS];
    psm_settings_t s;
    hal_settings_read(hw, SETTINGS_HALFWORDS);
    a->settings_valid = settings_decode(&s, hw);
    bool fixed = settings_sanitize(&s);
    bool clear_boot = s.boot_request != 0;
    s.boot_request = 0;                 /* the update request has been served */

    psu_init(&a->psu, &s);
    proto_init(&a->proto);
    input_init(&a->in);
    hal_backlight(s.brightness);
    ui_init(a);

    if (clear_boot)
        app_request_save(a, 300);
    else if (!a->settings_valid || fixed)
        app_request_save(a, 2000);
}

void app_enter_bootloader(app_t *a)
{
    psu_set_output(&a->psu, false);
    a->ui.screen = SCR_UPDATE;
    a->ui.full_redraw = true;
    ui_draw(a, hal_millis());
    a->psu.cfg.boot_request = 1;        /* stock flag, read by the bootloader */
    app_save_now(a);
    hal_delay_ms(10);
    hal_reset_to_bootloader();
}

void app_tick_1ms(app_t *a)
{
    psu_tick_1ms(&a->psu);
    if (a->beep_ms && --a->beep_ms == 0)
        hal_buzzer(0);
}

static void handle_link(app_t *a)
{
    bool was_online = a->proto.online;

    if (!hal_usb_vbus()) {
        if (proto_link_lost(&a->proto) == PROTO_EVT_SAVE) app_request_save(a, 200);
    } else {
        uint8_t buf[64];
        size_t n;
        while ((n = hal_usb_read(buf, sizeof buf)) > 0) {
            proto_evt_t e = proto_rx(&a->proto, &a->psu, buf, n);
            if (e == PROTO_EVT_SAVE) app_request_save(a, 200);
            if (e == PROTO_EVT_BOOTLOADER) app_enter_bootloader(a);
        }
    }
    proto_poll(&a->proto, &a->psu, hal_millis());

    if (a->proto.online != was_online) {
        a->locked = a->proto.online;    /* stock: PC session locks the panel */
        a->ui.full_redraw = true;
    }
    if (a->proto.ui_dirty) {
        a->proto.ui_dirty = false;
        hal_backlight(a->psu.cfg.brightness);
    }
}

void app_loop(app_t *a)
{
    static prot_t last_prot = PROT_OK;
    uint32_t now = hal_millis();

    handle_link(a);

    input_update(&a->in, hal_keys_raw(), hal_encoder_take(), now);
    input_event_t ev;
    while (input_get(&a->in, &ev)) {
        if (ev.key != KEY_NONE || ev.enc) app_beep(a, KEY_BEEP_MS);
        ui_handle(a, &ev);
    }

    prot_t pr = a->psu.prot;
    if (pr != last_prot) {
        last_prot = pr;
        if (pr != PROT_OK) {
            app_beep(a, PROT_BEEP_MS);
            ui_message(a, psu_prot_name(pr), C_RED, 0);
        }
    }

    if (a->save_pending && (int32_t)(now - a->save_at) >= 0)
        app_save_now(a);

    ui_draw(a, now);
}
