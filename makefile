MCU = attiny2313
F_CPU = 8000000UL
PROGRAMMER=snap_isp
STREAM_CHUNK_SIZE = 16

MCU_CFLAGS = -mmcu=$(MCU) -DF_CPU=$(F_CPU) -DSTREAM_CHUNK_SIZE=$(STREAM_CHUNK_SIZE) \
			 -std=gnu11 -Os -ffunction-sections -fdata-sections -Wl,--gc-sections

# MCU_CFLAGS += -fstack-usage -fdump-rtl-dfinish

all: 24xx-loader.elf 24xx-loader.hex 24xx-flasher

24xx-flasher: 24xx-flasher.o ./eeprom/eeprom_defs.c
	gcc -Wall -Wextra -D_GNU_SOURCE -o $@ $^

%.o: %.c
	gcc -c $< -o $@

%.hex: %.elf
	avr-objcopy -O ihex -R .eeprom $< $@

%.elf: %.c ./mcu/$(MCU).c
	avr-gcc $(MCU_CFLAGS) -o $@ $^

flash: 24xx-loader.hex
	avrdude -v -c $(PROGRAMMER) -p $(MCU) -U flash:w:$<

clean:
	rm -rf *.elf *.hex *.o 24xx-flasher *.su *.dfinish

size: 24xx-loader.elf
	avr-size -C -d $< --mcu=$(MCU)

.PHONY: all flash clean size

