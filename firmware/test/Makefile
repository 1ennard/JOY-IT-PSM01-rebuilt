# Host build of the portable application layer: unit tests + UI preview.
CC ?= cc
CFLAGS := -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -I. -I../src/app -fsanitize=address,undefined
APP := ../src/app/app.c ../src/app/psu.c ../src/app/protocol.c ../src/app/settings.c \
       ../src/app/input.c ../src/app/ui.c ../src/app/gfx.c ../src/app/fonts.c
IMG ?= ../../docs/img

all: test_main preview

test_main: test_main.c host_hal.c $(APP)
	$(CC) $(CFLAGS) $^ -lm -o $@

preview: preview.c host_hal.c $(APP)
	$(CC) $(CFLAGS) $^ -lm -o $@

run: test_main
	./test_main fixtures

png: preview
	mkdir -p $(IMG)
	./preview $(IMG)
	python3 -c "import glob,os;from PIL import Image;[ (Image.open(p).resize((640,480),Image.NEAREST).save(p[:-4]+'.png'),os.remove(p)) for p in glob.glob('$(IMG)/*.ppm')]"

clean:
	rm -f test_main preview *.ppm

.PHONY: all run png clean
