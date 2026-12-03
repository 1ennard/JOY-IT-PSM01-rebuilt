/*
 * PSM01-rebuilt firmware - AT32F415 hardware layer for the JT-PSM01.
 *
 * Peripheral set-up reproduces the register values the stock firmware
 * V1.0.1 programs (captured by emulating its init path, see
 * tools/re/emu.py and docs/hardware.md).
 */
#include "board.h"
#include "at32f415_conf.h"
#include "app/hal.h"
#include "app/app.h"
#include "app/psu.h"
#include "usb_conf.h"
#include "usb_core.h"
#include "usbd_int.h"
#include "cdc_class.h"
#include "cdc_desc.h"
#include <string.h>

/* ========================================================================
 * time
 * ====================================================================== */
static volatile uint32_t s_ms;

void SysTick_Handler(void)
{
    s_ms++;
    app_tick_1ms(&g_app);
}

uint32_t hal_millis(void) { return s_ms; }

void hal_delay_ms(uint32_t ms)
{
    uint32_t t0 = s_ms;
    while ((uint32_t)(s_ms - t0) < ms) { __NOP(); }
}

static void delay_us(uint32_t us)
{
    /* ~4 cycles per iteration at 144 MHz */
    volatile uint32_t n = us * 36u;
    while (n--) { }
}

void usb_delay_ms(uint32_t ms) { hal_delay_ms(ms); }
void usb_delay_us(uint32_t us) { delay_us(us); }

uint32_t psu_lock(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    return primask;
}

void psu_unlock(uint32_t key)
{
    if (!key) __enable_irq();
}

/* ========================================================================
 * clocks: HICK/2 * 36 = 144 MHz, AHB 144, APB1 72, APB2 72, USB 48
 * ====================================================================== */
static void clock_init(void)
{
    crm_reset();
    flash_psr_set(FLASH_WAIT_CYCLE_4);
    crm_clock_source_enable(CRM_CLOCK_SOURCE_HICK, TRUE);
    while (crm_flag_get(CRM_HICK_STABLE_FLAG) != SET) { }
    crm_pll_config(CRM_PLL_SOURCE_HICK, CRM_PLL_MULT_36);
    crm_clock_source_enable(CRM_CLOCK_SOURCE_PLL, TRUE);
    while (crm_flag_get(CRM_PLL_STABLE_FLAG) != SET) { }
    crm_ahb_div_set(CRM_AHB_DIV_1);
    crm_apb2_div_set(CRM_APB2_DIV_2);
    crm_apb1_div_set(CRM_APB1_DIV_2);
    crm_auto_step_mode_enable(TRUE);
    crm_sysclk_switch(CRM_SCLK_PLL);
    while (crm_sysclk_switch_status_get() != CRM_SCLK_PLL) { }
    crm_auto_step_mode_enable(FALSE);
    system_core_clock_update();
    crm_usb_clock_div_set(CRM_USB_DIV_3);
    crm_adc_clock_div_set(CRM_ADC_DIV_4);   /* 18 MHz (stock: 36 MHz, above spec) */

    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOF_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR1_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR2_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR4_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR9_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR10_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_SPI1_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_ADC1_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_DMA1_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_OTGFS1_PERIPH_CLOCK, TRUE);
}

/* ========================================================================
 * GPIO - output latches first so nothing glitches high
 * ====================================================================== */
static void gpio_board_init(void)
{
    GPIOB->clr = PIN_STAGE_EN | PIN_OUT_SW;          /* power path off */
    GPIOA->odt = GPIOA_ODR;
    GPIOB->odt = GPIOB_ODR;
    GPIOC->odt = (GPIOC->odt & 0x1FFFu) | GPIOC_ODR;
    GPIOF->odt = (GPIOF->odt & ~0xC0u) | GPIOF_ODR;

    IOMUX->remap7 = (IOMUX->remap7 & ~0x00070000u) | IOMUX_REMAP7_SWD;
    IOMUX->remap3 = (IOMUX->remap3 & ~0x0000000Fu) | IOMUX_REMAP3_TMR9;

    GPIOA->cfglr = GPIOA_CFGLR;
    GPIOA->cfghr = GPIOA_CFGHR;
    GPIOB->cfglr = GPIOB_CFGLR;
    GPIOB->cfghr = GPIOB_CFGHR;
    GPIOC->cfghr = (GPIOC->cfghr & ~GPIOC_CFGHR_MASK) | GPIOC_CFGHR;
    GPIOF->cfglr = (GPIOF->cfglr & ~GPIOF_CFGLR_MASK) | GPIOF_CFGLR;
}

/* ========================================================================
 * timers
 * ====================================================================== */
static void pwm_timer(tmr_type *t, uint32_t pr, uint32_t div, uint32_t ctrl2, uint32_t cm1, uint32_t cm2, uint32_t cctrl)
{
    t->ctrl1 = 0;
    t->ctrl2 = ctrl2;      /* output idle states as written by stock */
    t->pr = pr;
    t->div = div;
    t->cm1 = cm1;
    t->cm2 = cm2;
    t->cctrl = cctrl;
    t->c1dt = t->c2dt = t->c3dt = t->c4dt = 0;
    t->swevt = 1;            /* load PR/DIV */
    t->brk = 0x8000u;        /* OEN (needed on TMR1/TMR9/TMR10 class timers) */
    t->ctrl1 = 0x81u;        /* PRBEN | TMREN */
}

static void timers_init(void)
{
    /* stock: CMx = PWM mode B + preload, CxP=1 -> active high, duty = CxDT/(PR+1) */
    pwm_timer(TMR9,  TMR9_PR,  0,         0x0500u, 0x7878u, 0,       0x0077u);  /* CH1 Vset, CH2 Iset */
    pwm_timer(TMR2,  TMR2_PR,  0,         0x0400u, 0x7800u, 0,       0x0070u);  /* CH2 drive          */
    pwm_timer(TMR10, TMR10_PR, TMR10_DIV, 0x0100u, 0x0078u, 0,       0x0007u);  /* CH1 bias           */
    pwm_timer(TMR4,  TMR4_PR,  TMR4_DIV,  0x4100u, 0x0078u, 0x7800u, 0x7007u);  /* CH1 BL, CH4 buzzer */
    TMR10->c1dt = HAL_BIAS_OFF;
}

void hal_set_vset_pwm(uint16_t c) { TMR9->c1dt = c > HAL_PWM_FULL ? HAL_PWM_FULL : c; }
void hal_set_iset_pwm(uint16_t c) { TMR9->c2dt = c > HAL_PWM_FULL ? HAL_PWM_FULL : c; }
void hal_drive_pwm(uint16_t c)    { TMR2->c2dt = c; }
void hal_bias_pwm(uint16_t c)     { TMR10->c1dt = c; }
void hal_stage_enable(bool on)    { if (on) GPIOB->scr = PIN_STAGE_EN; else GPIOB->clr = PIN_STAGE_EN; }
void hal_output_switch(bool on)   { if (on) GPIOB->scr = PIN_OUT_SW;   else GPIOB->clr = PIN_OUT_SW; }
void hal_backlight(uint8_t level) { TMR4->c1dt = (uint32_t)(level > 14 ? 14 : level) * 30u; }
void hal_buzzer(uint8_t duty)     { TMR4->c4dt = duty; }

/* ========================================================================
 * ADC1 + DMA1 CH1, triggered by TMR1 CH1 at 5 kHz
 * scan: ch0 Vin, ch2 Vout, ch3 Iout, ch4 NTC, ch9 CC/CV sense
 * ====================================================================== */
#define ADC_BUF_LEN (ADC_NCH * ADC_SAMPLES_PER_BLOCK)
static volatile uint16_t s_adc_buf[ADC_BUF_LEN];

static void adc_init(void)
{
    dma_flexible_config(DMA1, FLEX_CHANNEL1, DMA_FLEXIBLE_ADC1);
    DMA1_CHANNEL1->ctrl = 0;
    DMA1_CHANNEL1->paddr = (uint32_t)&ADC1->odt;
    DMA1_CHANNEL1->maddr = (uint32_t)s_adc_buf;
    DMA1_CHANNEL1->dtcnt = ADC_BUF_LEN;
    DMA1_CHANNEL1->ctrl = 0x25A2u;          /* stock: hi prio, 16/16 bit, MINC, circular, FDTIEN */
    DMA1_CHANNEL1->ctrl |= 1u;

    ADC1->ctrl1 = 0x100u;                   /* SQEN */
    ADC1->spt2 = 0x38007FC7u;               /* ch0,2,3,4,9: 239.5 cycles */
    ADC1->osq1 = (ADC_NCH - 1u) << 20;
    ADC1->osq3 = (0u << 0) | (2u << 5) | (3u << 10) | (4u << 15) | (9u << 20);
    ADC1->ctrl2 = 0x00100101u;              /* ADCEN | OCDMAEN | OCTEN, trigger TMR1 CH1 */
    delay_us(20);
    adc_calibration_init(ADC1);
    while (adc_calibration_init_status_get(ADC1)) { }
    adc_calibration_start(ADC1);
    while (adc_calibration_status_get(ADC1)) { }

    /* TMR1: 144 MHz / 14400 = 10 kHz, PR 1 -> 5 kHz, CH1 PWM A, CC1 = 1 */
    TMR1->ctrl1 = 0;
    TMR1->pr = TMR1_PR;
    TMR1->div = TMR1_DIV;
    TMR1->cm1 = 0x0060u;
    TMR1->cctrl = 0x0003u;
    TMR1->c1dt = 1;
    TMR1->swevt = 1;
    TMR1->brk = 0x8000u;
    TMR1->ctrl1 = 1u;

    nvic_irq_enable(DMA1_Channel1_IRQn, 2, 0);
}

void DMA1_Channel1_IRQHandler(void)
{
    if (DMA1->sts & DMA1_FDT1_FLAG) {
        DMA1->clr = DMA1_FDT1_FLAG | DMA1_GL1_FLAG;
        uint16_t sum[ADC_NCH] = { 0 };
        for (unsigned i = 0; i < ADC_BUF_LEN; i++)
            sum[i % ADC_NCH] = (uint16_t)(sum[i % ADC_NCH] + s_adc_buf[i]);
        psu_adc_block(&g_app.psu, sum);
    } else {
        DMA1->clr = DMA1_GL1_FLAG;
    }
}

/* ========================================================================
 * keys + encoder (stock decoder, two valid transitions per detent)
 * ====================================================================== */
static volatile int16_t s_enc;
static uint8_t s_enc_state;
static int8_t s_enc_fw, s_enc_bw;

uint8_t hal_keys_raw(void)
{
    uint32_t b = ~GPIOB->idt, c = ~GPIOC->idt;
    uint8_t k = 0;
    if (b & (1u << 3))  k |= 1u << 0;   /* K1 MENU  */
    if (b & (1u << 4))  k |= 1u << 1;   /* K2 GROUP */
    if (b & (1u << 5))  k |= 1u << 2;   /* K3 LEFT  */
    if (b & (1u << 13)) k |= 1u << 3;   /* K4 RIGHT */
    if (b & (1u << 7))  k |= 1u << 4;   /* K5 SET   */
    if (c & KEY6_C_PIN) k |= 1u << 5;   /* K6 POWER */
    return k;
}

static void encoder_sample(void)
{
    uint32_t i = GPIOC->idt;
    uint8_t s = (uint8_t)(((i & PIN_ENC_A) ? 1u : 0u) | ((i & PIN_ENC_B) ? 2u : 0u));
    if (s == s_enc_state) return;
    /* forward sequence 0 -> 1 -> 3 -> 2 -> 0 (stock sub_801acd0) */
    static const int8_t dir[4][4] = {
        /* to:   0   1   2   3 */
        /*0*/ {  0, +1, -1,  0 },
        /*1*/ { -1,  0,  0, +1 },
        /*2*/ { +1,  0,  0, -1 },
        /*3*/ {  0, -1, +1,  0 },
    };
    int8_t d = dir[s_enc_state][s];
    if (d > 0) { s_enc_fw++; s_enc_bw = 0; }
    else if (d < 0) { s_enc_bw++; s_enc_fw = 0; }
    if (s_enc_fw >= 2) { s_enc++; s_enc_fw = 0; }
    if (s_enc_bw >= 2) { s_enc--; s_enc_bw = 0; }
    s_enc_state = s;
}

void EXINT15_10_IRQHandler(void)
{
    EXINT->intsts = PIN_ENC_A | PIN_ENC_B;
    encoder_sample();
}

int16_t hal_encoder_take(void)
{
    uint32_t k = psu_lock();
    int16_t v = s_enc;
    s_enc = 0;
    psu_unlock(k);
    return v;
}

static void encoder_init(void)
{
    IOMUX->exintc4 = (IOMUX->exintc4 & ~0x0FF0u) | IOMUX_EXINTC4_PC13_14;
    EXINT->polcfg1 |= PIN_ENC_A | PIN_ENC_B;
    EXINT->polcfg2 |= PIN_ENC_A | PIN_ENC_B;
    EXINT->intsts = PIN_ENC_A | PIN_ENC_B;
    EXINT->inten |= PIN_ENC_A | PIN_ENC_B;
    uint32_t i = GPIOC->idt;
    s_enc_state = (uint8_t)(((i & PIN_ENC_A) ? 1u : 0u) | ((i & PIN_ENC_B) ? 2u : 0u));
    nvic_irq_enable(EXINT15_10_IRQn, 3, 0);
}

/* ========================================================================
 * LCD: ST7789, SPI1 half-duplex TX, mode 3, 36 MHz; DC=PB10 CS=PB2 RST=PB0
 * ====================================================================== */
static inline void spi_wait_idle(void)
{
    while (!(SPI1->sts & 0x02u)) { }      /* TDBE */
    while (SPI1->sts & 0x80u) { }         /* BF   */
}

static inline void spi_tx(uint8_t b)
{
    while (!(SPI1->sts & 0x02u)) { }
    SPI1->dt = b;
}

static void lcd_cmd(uint8_t c)
{
    spi_wait_idle();
    GPIOB->clr = PIN_LCD_DC;
    spi_tx(c);
    spi_wait_idle();
    GPIOB->scr = PIN_LCD_DC;
}

static void lcd_cmd_data(uint8_t c, const uint8_t *d, size_t n)
{
    lcd_cmd(c);
    while (n--) spi_tx(*d++);
}

void hal_lcd_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    uint8_t ca[4] = { (uint8_t)(x0 >> 8), (uint8_t)x0, (uint8_t)(x1 >> 8), (uint8_t)x1 };
    uint8_t ra[4] = { (uint8_t)(y0 >> 8), (uint8_t)y0, (uint8_t)(y1 >> 8), (uint8_t)y1 };
    lcd_cmd_data(0x2A, ca, 4);
    lcd_cmd_data(0x2B, ra, 4);
    lcd_cmd(0x2C);
}

void hal_lcd_push(const uint16_t *px, size_t n)
{
    while (n--) {
        uint16_t c = *px++;
        spi_tx((uint8_t)(c >> 8));
        spi_tx((uint8_t)c);
    }
}

void hal_lcd_fill(uint16_t c, size_t n)
{
    uint8_t hi = (uint8_t)(c >> 8), lo = (uint8_t)c;
    while (n--) { spi_tx(hi); spi_tx(lo); }
}

static void lcd_init(void)
{
    SPI1->ctrl1 = 0;
    SPI1->ctrl2 = 0;
    SPI1->ctrl1 = 0xC307u;   /* SLBEN|SLBTD|SWCSEN|SWCSIL|MSTEN|CLKPOL|CLKPHA, /2 */
    SPI1->ctrl1 |= 0x40u;    /* SPIEN (stock value 0xC347) */

    GPIOB->clr = PIN_LCD_CS;
    GPIOB->scr = PIN_LCD_RST; hal_delay_ms(5);
    GPIOB->clr = PIN_LCD_RST; hal_delay_ms(20);
    GPIOB->scr = PIN_LCD_RST; hal_delay_ms(120);

    /* init sequence captured from the stock firmware */
    static const uint8_t b2[] = { 0x0C, 0x0C, 0x00, 0x33, 0x33 };
    static const uint8_t e0[] = { 0xD0, 0x01, 0x08, 0x0F, 0x11, 0x2A, 0x36, 0x55, 0x44, 0x3A, 0x0B, 0x06, 0x11, 0x20 };
    static const uint8_t e1[] = { 0xD0, 0x02, 0x07, 0x0A, 0x0B, 0x18, 0x34, 0x43, 0x4A, 0x2B, 0x1B, 0x1C, 0x22, 0x1F };
    lcd_cmd(0x11); hal_delay_ms(120);
    lcd_cmd_data(0x36, (const uint8_t[]){ 0x00 }, 1);
    lcd_cmd_data(0x3A, (const uint8_t[]){ 0x05 }, 1);
    lcd_cmd_data(0xB2, b2, sizeof b2);
    lcd_cmd_data(0xB7, (const uint8_t[]){ 0x35 }, 1);
    lcd_cmd_data(0xBB, (const uint8_t[]){ 0x28 }, 1);
    lcd_cmd_data(0xC0, (const uint8_t[]){ 0x2C }, 1);
    lcd_cmd_data(0xC2, (const uint8_t[]){ 0x01 }, 1);
    lcd_cmd_data(0xC3, (const uint8_t[]){ 0x0B }, 1);
    lcd_cmd_data(0xC4, (const uint8_t[]){ 0x20 }, 1);
    lcd_cmd_data(0xC6, (const uint8_t[]){ 0x0F }, 1);
    lcd_cmd_data(0xD0, (const uint8_t[]){ 0xA4, 0xA1 }, 2);
    lcd_cmd_data(0xE0, e0, sizeof e0);
    lcd_cmd_data(0xE1, e1, sizeof e1);
    lcd_cmd(0x29);
    lcd_cmd_data(0x36, (const uint8_t[]){ 0x60 }, 1);   /* landscape 320x240 */
    hal_lcd_window(0, 0, LCD_W - 1, LCD_H - 1);
    hal_lcd_fill(0x0000, (size_t)LCD_W * LCD_H);
    spi_wait_idle();
}

/* ========================================================================
 * settings flash (2 KiB sector 0x0803F800, record at +0x400)
 * ====================================================================== */
void hal_settings_read(uint16_t *hw, size_t count)
{
    const uint16_t *src = (const uint16_t *)(SETTINGS_SECTOR + SETTINGS_OFFSET);
    for (size_t i = 0; i < count; i++) hw[i] = src[i];
}

bool hal_settings_write(const uint16_t *hw, size_t count)
{
    static uint16_t sector[FLASH_SECTOR_SIZE / 2];
    if (count > (FLASH_SECTOR_SIZE - SETTINGS_OFFSET) / 2) return false;
    memcpy(sector, (const void *)SETTINGS_SECTOR, sizeof sector);
    memcpy(&sector[SETTINGS_OFFSET / 2], hw, count * 2);

    bool ok = true;
    flash_unlock();
    if (flash_sector_erase(SETTINGS_SECTOR) != FLASH_OPERATE_DONE) ok = false;
    for (size_t i = 0; ok && i < FLASH_SECTOR_SIZE / 2; i++) {
        if (sector[i] == 0xFFFFu) continue;
        if (flash_halfword_program(SETTINGS_SECTOR + 2u * i, sector[i]) != FLASH_OPERATE_DONE) ok = false;
    }
    flash_lock();
    return ok && memcmp((const void *)(SETTINGS_SECTOR + SETTINGS_OFFSET), hw, count * 2) == 0;
}

/* ========================================================================
 * USB CDC (Artery middleware, VID 2E3C PID 5740 like the stock firmware)
 * ====================================================================== */
otg_core_type otg_core_struct;
static uint8_t s_tx_queue[512];
static uint16_t s_tx_len;
static uint8_t s_tx_inflight[512];
static uint8_t s_rx_tmp[USBD_CDC_OUT_MAXPACKET_SIZE];
static uint8_t s_rx_buf[256];
static uint16_t s_rx_head, s_rx_tail;
static bool s_need_zlp;

void usb_usart_config(linecoding_type linecoding) { (void)linecoding; }

void OTGFS1_IRQHandler(void)
{
    usbd_irq_handler(&otg_core_struct);
}

static void usb_init(void)
{
    crm_periph_reset(CRM_OTGFS1_PERIPH_RESET, TRUE);   /* clean state after the bootloader */
    crm_periph_reset(CRM_OTGFS1_PERIPH_RESET, FALSE);
    nvic_irq_enable(OTGFS1_IRQn, 1, 0);
    usbd_init(&otg_core_struct, USB_FULL_SPEED_CORE_ID, USB_ID, &cdc_class_handler, &cdc_desc_handler);
}

static void usb_service(void)
{
    if (usbd_connect_state_get(&otg_core_struct.dev) != USB_CONN_STATE_CONFIGURED) {
        s_tx_len = 0;
        return;
    }
    uint16_t n = usb_vcp_get_rxdata(&otg_core_struct.dev, s_rx_tmp);
    for (uint16_t i = 0; i < n; i++) {
        uint16_t next = (uint16_t)((s_rx_head + 1u) % sizeof s_rx_buf);
        if (next == s_rx_tail) break;
        s_rx_buf[s_rx_head] = s_rx_tmp[i];
        s_rx_head = next;
    }
    /* the OTG ISR streams from s_tx_inflight until the transfer completes,
     * so only refill it once the previous IN transfer has finished */
    cdc_struct_type *cdc = (cdc_struct_type *)otg_core_struct.dev.class_handler->pdata;
    if (!cdc->g_tx_completed) return;
    if (s_need_zlp) {                       /* terminate 64*n byte transfers */
        s_need_zlp = false;
        usb_vcp_send_data(&otg_core_struct.dev, s_tx_inflight, 0);
        return;
    }
    if (s_tx_len) {
        uint16_t n = s_tx_len;
        memcpy(s_tx_inflight, s_tx_queue, n);
        if (usb_vcp_send_data(&otg_core_struct.dev, s_tx_inflight, n) == SUCCESS) {
            s_tx_len = 0;
            s_need_zlp = (n % USBD_CDC_IN_MAXPACKET_SIZE) == 0;
        }
    }
}

bool hal_usb_vbus(void)
{
    return (GPIOF->idt & PIN_VBUS_N) == 0;
}

size_t hal_usb_read(uint8_t *buf, size_t max)
{
    usb_service();
    size_t n = 0;
    while (n < max && s_rx_tail != s_rx_head) {
        buf[n++] = s_rx_buf[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1u) % sizeof s_rx_buf);
    }
    return n;
}

bool hal_usb_write(const uint8_t *buf, size_t len)
{
    if (usbd_connect_state_get(&otg_core_struct.dev) != USB_CONN_STATE_CONFIGURED) return false;
    if (len > sizeof s_tx_queue - s_tx_len) {
        usb_service();
        if (len > sizeof s_tx_queue - s_tx_len) return false;   /* host not reading: drop */
    }
    memcpy(s_tx_queue + s_tx_len, buf, len);
    s_tx_len = (uint16_t)(s_tx_len + len);
    return true;
}

/* ========================================================================
 * system
 * ====================================================================== */
void hal_reset_to_bootloader(void)
{
    __disable_irq();
    usb_disconnect(OTG1_GLOBAL);
    for (volatile uint32_t i = 0; i < 2000000u; i++) { }
    NVIC_SystemReset();
}

/* fail safe for every fault: power path off first, then reset */
static void fault_safe_reset(void)
{
    GPIOB->clr = PIN_STAGE_EN | PIN_OUT_SW;
    TMR9->c1dt = 0;
    TMR9->c2dt = 0;
    TMR2->c2dt = 0;
    NVIC_SystemReset();
}

void HardFault_Handler(void)  { fault_safe_reset(); }
void NMI_Handler(void)        { fault_safe_reset(); }
void MemManage_Handler(void)  { fault_safe_reset(); }
void BusFault_Handler(void)   { fault_safe_reset(); }
void UsageFault_Handler(void) { fault_safe_reset(); }

void hal_board_init(void)
{
    nvic_vector_table_set(NVIC_VECTTAB_FLASH, APP_BASE - FLASH_BASE);
    nvic_priority_group_config(NVIC_PRIORITY_GROUP_4);
    clock_init();
    SysTick_Config(SystemCoreClock / 1000u);
    NVIC_SetPriority(SysTick_IRQn, 2);
    gpio_board_init();
    timers_init();
    lcd_init();
}

void hal_board_start(void)
{
    adc_init();
    encoder_init();
    usb_init();
}

void hal_board_poll(void)
{
    usb_service();
}
