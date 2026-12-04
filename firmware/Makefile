# PSM01-rebuilt firmware
#
#   make            build build/psm01-rebuilt.{elf,bin,hex}
#   make fixtures   generate golden test data from the stock image (needs
#                   tools/re/fetch_artifacts.sh first; never committed)
#   make test       run host unit tests (builds the fixtures if missing)
#   make emu        boot the ARM image in the emulator, compare with stock set-up
#   make preview    render the UI screens to docs/img/*.png (host)
#   make clean
#
# The .bin is what you copy onto the PSM01's USB bootloader drive.

PREFIX  ?= arm-none-eabi-
CC      := $(PREFIX)gcc
OBJCOPY := $(PREFIX)objcopy
SIZE    := $(PREFIX)size
PY      ?= python3

BUILD   := build
TARGET  := $(BUILD)/psm01-rebuilt
VERSION := 1.0.0

# golden data is produced locally from Joy-IT's image; nothing derived from
# it is kept in git
STOCK   ?= ../tools/re/work/fw/APP_JT-PSM01_V1.0.1_260709.bin
FIXDIR  := test/fixtures
FIXTURES := $(FIXDIR)/.stamp

V := vendor/artery
INC := -Isrc -Isrc/app -I$(V)/cmsis/core -I$(V)/cmsis/device -I$(V)/drivers/inc \
       -I$(V)/usb/inc -I$(V)/usb/cdc

DEFS := -DAT32F415RCT7 -DUSE_STDPERIPH_DRIVER -DVECT_TAB_OFFSET=0x7800

CPU  := -mcpu=cortex-m4 -mthumb -mfloat-abi=soft
CFLAGS := $(CPU) $(DEFS) $(INC) -Os -g3 -std=gnu11 -ffunction-sections -fdata-sections \
          -Wall -Wextra -Wno-unused-parameter -fno-common
VENDOR_CFLAGS := $(filter-out -Wall -Wextra,$(CFLAGS)) -w
LDFLAGS := $(CPU) -T ld/psm01_app.ld -Wl,--gc-sections -Wl,-Map=$(TARGET).map \
           --specs=nano.specs --specs=nosys.specs -lm

APP_SRC := src/main.c src/hal_at32.c src/syscalls.c \
           src/app/app.c src/app/psu.c src/app/protocol.c src/app/settings.c \
           src/app/input.c src/app/ui.c src/app/gfx.c src/app/fonts.c

VENDOR_SRC := $(V)/cmsis/device/system_at32f415.c \
              $(addprefix $(V)/drivers/src/at32f415_,crm.c gpio.c tmr.c adc.c dma.c flash.c misc.c exint.c usb.c) \
              $(V)/usb/src/usb_core.c $(V)/usb/src/usbd_core.c $(V)/usb/src/usbd_int.c $(V)/usb/src/usbd_sdr.c \
              $(V)/usb/cdc/cdc_class.c $(V)/usb/cdc/cdc_desc.c

ASM_SRC := $(V)/cmsis/device/startup_at32f415.s

APP_OBJ    := $(patsubst %.c,$(BUILD)/%.o,$(APP_SRC))
VENDOR_OBJ := $(patsubst %.c,$(BUILD)/%.o,$(VENDOR_SRC))
ASM_OBJ    := $(patsubst %.s,$(BUILD)/%.o,$(ASM_SRC))

all: $(TARGET).bin $(TARGET).hex
	@$(SIZE) $(TARGET).elf
	@$(PY) tools/check_image.py $(TARGET).bin

$(APP_OBJ): $(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(VENDOR_OBJ): $(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(VENDOR_CFLAGS) -c $< -o $@

$(ASM_OBJ): $(BUILD)/%.o: %.s
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -c $< -o $@

$(TARGET).elf: $(APP_OBJ) $(VENDOR_OBJ) $(ASM_OBJ) ld/psm01_app.ld
	$(CC) $(APP_OBJ) $(VENDOR_OBJ) $(ASM_OBJ) $(LDFLAGS) -o $@

$(TARGET).bin: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@
	cp $@ $(BUILD)/APP_JT-PSM01_REBUILT_V$(VERSION).bin

$(TARGET).hex: $(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

fonts:
	$(PY) tools/gen_fonts.py src/app/fonts.c

fixtures: $(FIXTURES)

$(FIXTURES): $(STOCK) ../tools/re/make_fixtures.py ../tools/re/psm01_emu.py
	$(PY) ../tools/re/make_fixtures.py $(STOCK) $(FIXDIR)
	touch $@

$(STOCK):
	@echo "stock image $(STOCK) missing: run tools/re/fetch_artifacts.sh" >&2; exit 1

test: $(FIXTURES)
	$(MAKE) -C test run

preview:
	$(MAKE) -C test png

emu: $(TARGET).bin $(FIXTURES)
	cd test && $(PY) emu_smoke.py ../$(TARGET).elf ../$(TARGET).bin

clean:
	rm -rf $(BUILD)
	$(MAKE) -C test clean

.PHONY: all fonts fixtures test preview emu clean
