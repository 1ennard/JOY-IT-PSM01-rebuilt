/*
 * PSM01-rebuilt firmware - application object (portable).
 */
#ifndef PSM01_APP_H
#define PSM01_APP_H

#include <stdint.h>
#include <stdbool.h>
#include "psu.h"
#include "protocol.h"
#include "input.h"

typedef enum { SCR_MAIN = 0, SCR_MENU, SCR_UPDATE } screen_t;
typedef enum { EDIT_NONE = 0, EDIT_VSET, EDIT_ISET } main_edit_t;

#define UI_CACHE_FIELDS 24
#define UI_CACHE_LEN    32

typedef struct {
    screen_t    screen;
    bool        full_redraw;
    main_edit_t main_edit;
    int8_t      cursor;          /* digit index into the step table */
    uint16_t    menu_sel, menu_top;
    bool        menu_editing;
    float       edit_value;      /* value being edited in the menu  */
    uint32_t    msg_until;
    char        msg[48];
    uint16_t    msg_color;
    uint32_t    last_draw;
    char        cache[UI_CACHE_FIELDS][UI_CACHE_LEN];
} ui_t;

typedef struct {
    psu_t    psu;
    proto_t  proto;
    input_t  in;
    ui_t     ui;
    bool     locked;
    bool     save_pending;
    uint32_t save_at;
    uint16_t beep_ms;
    bool     settings_valid;     /* record had the stock magic at boot */
} app_t;

void app_init(app_t *a);
void app_loop(app_t *a);           /* one main-loop iteration */
void app_tick_1ms(app_t *a);       /* SysTick ISR */
void app_request_save(app_t *a, uint32_t delay_ms);
bool app_save_now(app_t *a);
void app_beep(app_t *a, uint16_t ms);
void app_enter_bootloader(app_t *a);

/* UI (ui.c) */
void ui_init(app_t *a);
void ui_handle(app_t *a, const input_event_t *ev);
void ui_draw(app_t *a, uint32_t now);
void ui_message(app_t *a, const char *msg, uint16_t color, uint32_t ms);
void ui_invalidate(app_t *a);

extern app_t g_app;

#endif
