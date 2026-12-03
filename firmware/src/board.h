/*
 * JT-PSM01 board definition (recovered from stock firmware V1.0.1).
 * MCU: Artery AT32F415xC (Cortex-M4, 256 KiB flash, 32 KiB SRAM), 144 MHz
 * from HICK/2 x 36.  See docs/hardware.md for the evidence behind each line.
 */
#ifndef PSM01_BOARD_H
#define PSM01_BOARD_H

#include "at32f415.h"

/* ---- memory map --------------------------------------------------------- */
#define APP_BASE            0x08007800u   /* behind the 30 KiB USB-MSC bootloader */
#define SETTINGS_SECTOR     0x0803F800u   /* 2 KiB sector, record in upper half   */
#define SETTINGS_OFFSET     0x400u
#define FLASH_SECTOR_SIZE   0x800u

/* ---- final GPIO configuration words (CFGLR/CFGHR/ODR) of the stock image - */
/* PA0 ADC Vin | PA1 TMR2_CH2 | PA2 ADC Vout | PA3 ADC Iout | PA4 ADC NTC
 * PA5 SPI1_SCK | PA6 in-pd | PA7 SPI1_MOSI | PA8 n/c | PA9 USART1_TX
 * PA10 USART1_RX | PA11/12 USB | PA15 out high                             */
#define GPIOA_CFGLR         0x98900090u
#define GPIOA_CFGHR         0x14444894u   /* PA8/11..14 stay at reset value */
#define GPIOA_ODR           0x00008400u
/* PB0 LCD_RST | PB1 ADC CC/CV | PB2 LCD_CS | PB3 K1 | PB4 K2 | PB5 K3
 * PB6 TMR4_CH1 backlight | PB7 K5 | PB8 TMR10_CH1 bias | PB9 TMR4_CH4 buzzer
 * PB10 LCD_DC | PB11 stage enable | PB12 output switch | PB13 K4
 * PB14 TMR9_CH1 Vset | PB15 TMR9_CH2 Iset                                  */
#define GPIOB_CFGLR         0x89888101u
#define GPIOB_CFGHR         0x99811199u
#define GPIOB_ODR           0x000020B9u   /* pull-ups K1..K5, RST/CS/... */
/* PC13/PC14 encoder (pull-down), PC15 K6 POWER (pull-up)                  */
#define GPIOC_CFGHR_MASK    0xFFF00000u
#define GPIOC_CFGHR         0x88800000u
#define GPIOC_ODR           0x00008000u
/* PF6 USB VBUS sense (low = connected, pull-up), PF7 out low              */
#define GPIOF_CFGLR_MASK    0xFF000000u
#define GPIOF_CFGLR         0x18000000u
#define GPIOF_ODR           0x00000040u

#define PIN_LCD_RST         (1u << 0)     /* GPIOB */
#define PIN_LCD_CS          (1u << 2)     /* GPIOB */
#define PIN_LCD_DC          (1u << 10)    /* GPIOB */
#define PIN_STAGE_EN        (1u << 11)    /* GPIOB */
#define PIN_OUT_SW          (1u << 12)    /* GPIOB */
#define PIN_VBUS_N          (1u << 6)     /* GPIOF */
#define PIN_ENC_A           (1u << 13)    /* GPIOC */
#define PIN_ENC_B           (1u << 14)    /* GPIOC */

/* keys: K1..K6 */
#define KEYS_B_MASK         ((1u << 3) | (1u << 4) | (1u << 5) | (1u << 13) | (1u << 7))
#define KEY6_C_PIN          (1u << 15)

/* ---- IOMUX ------------------------------------------------------------- */
#define IOMUX_REMAP3_TMR9   0x00000002u   /* TMR9 CH1/CH2 -> PB14/PB15 */
#define IOMUX_REMAP7_SWD    0x00020000u   /* JTAG off, SWD on (frees PB3/PB4/PA15) */
#define IOMUX_EXINTC4_PC13_14 0x00000220u

/* ---- timers (values as programmed by the stock firmware) --------------- */
#define TMR9_PR             20000u        /* 7.2 kHz, Vset/Iset PWM-DAC  */
#define TMR2_PR             360u          /* ~400 kHz drive              */
#define TMR10_PR            3600u         /* 20 kHz bias, DIV = 1        */
#define TMR10_DIV           1u
#define TMR4_PR             500u          /* 2 kHz backlight + buzzer    */
#define TMR4_DIV            143u
#define TMR1_PR             1u            /* ADC trigger 5 kHz           */
#define TMR1_DIV            14399u

#endif
