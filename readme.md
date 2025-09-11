# 24xx-avr-flasher

**Very catchy name :3**

Very simple 24-series I2C EEPROM programmer software for UART-capable AVR MCUs.

It's intended for use in the following topology:

```
PC (linux :3) --(USB)--> USB-UART bridge --(UART)--> AVR-MCU --(100kHz I2C)--> 24XX
```

Example circuit:

**TODO** (just read datasheets smh my head)

## Usage

This project depends on `avr-gcc`, `avr-objcpy`, with optional `avrdude` dependency for flashing onto MCU. `24xx-flasher` is compiled with `-D_GNU_SOURCE`.

First step is to modify the first lines of [makefile](<makefile>) to match Your hardware setup (MCU clock, your programmer, etc.).

Second step, is running `make` in root of the project, and fixing my terrible code. This will (hopefully) compile all binaries and hex files.

Third step is uploading the code to Your AVR MCU. You can use `make flash` for that, if you're fine with using avrdude.

With the software on Your AVR-MCU, the only thing left is to run `24xx-flasher` executable, with path to your USB-UART bridge (`/dev/ttyUSB*` probably), path to your binary file and your EEPROM model (run `./24xx-flasher --help` for more info). Software should do the rest.

## Adding support for more EEPROMs

If your i2c EEPROM is a relatively "normal" one, it's as simple as adding ```struct eeprom_definition``` (see [eeprom.h](eeprom.h)) with parameters taken from datasheet to [eeprom_defs.h](<eeprom/eeprom_defs.h>) static array. If it's not normal, or You can't get it to work, You may need to look into the MCU I2C communication protocol implementation for your target MCU, and implement the "weirdness" yourself.

## Adding support for more MCUs

To add support for new MCU, You need to create file with name `$(MCU).c` in `./mcu`, and implement [mcu.h](<mcu.h>) API.

## License

see [LICENSE](LICENSE)
