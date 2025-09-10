MCU = atmega328p
F_CPU = 16000000UL
PROGRAMMER=snap_isp

MCU_CPPFLAGS = -mmcu=$(MCU) -DF_CPU=$(F_CPU) -std=gnu++17 -O2 \
           -ffunction-sections -fdata-sections -Wl,--gc-sections \
           -fno-exceptions -fno-rtti -fno-use-cxa-atexit -DUSE_VIRTUAL

LOCAL_CPPFLAGS = -std=gnu++17 -D_GNU_SOURCE -O2 -Wall -Wextra -Werror

all: a328p-24aa01-loader.hex a328p-24aa01-flasher upload

a328p-24aa01-flasher: a328p-24aa01-flasher.o
	g++ $< -o $@

%.o: %.cpp
	g++ -c $< -o $@ $(LOCAL_CPPFLAGS)

%.hex: %.elf
	avr-objcopy -O ihex -R .eeprom $< $@

%.elf: %.cpp
	avr-g++ $(MCU_CPPFLAGS) -DCPP_V -o $@ $<

upload: a328p-24aa01-loader.hex
	avrdude -v -c $(PROGRAMMER) -p $(MCU) -U flash:w:$<

clean:
	rm -rf *.elf *.hex *.o a328p-24aa01-flasher

.PHONY: all flash
