MCU = atmega328p
F_CPU = 16000000UL
PROGRAMMER=snap_isp

MCU_CFLAGS = -mmcu=$(MCU) -DF_CPU=$(F_CPU) -DSTREAM_CHUNK_SIZE=128 -std=gnu11 -O2 \
           -ffunction-sections -fdata-sections -Wl,--gc-sections

all: 24xx-loader.hex 24xx-flasher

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
	rm -rf *.elf *.hex *.o 24xx-flasher

.PHONY: all flash clean

