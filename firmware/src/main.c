/*
 * PSM01-rebuilt firmware - entry point.
 *
 * Open replacement application for the Joy-IT JT-PSM01 (AT32F415).  It is
 * linked at 0x08007800 and leaves the stock USB mass-storage bootloader at
 * 0x08000000 untouched, so the stock firmware can always be restored.
 */
#include "app/app.h"
#include "app/hal.h"

void hal_board_init(void);
void hal_board_start(void);
void hal_board_poll(void);

int main(void)
{
    hal_board_init();          /* clocks, GPIO (power path off), PWM, LCD */
    app_init(&g_app);          /* settings -> PSU model -> UI             */
    hal_board_start();         /* ADC/DMA, encoder, USB                   */

    for (;;) {
        hal_board_poll();
        app_loop(&g_app);
    }
}
