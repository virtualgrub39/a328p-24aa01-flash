# A328P-24AA01-FLASH

**Very catchy name :3**

Very simple `24AA01` I2C EEPROM programmer software for `ATmega328p` MCU.

It's intended for use in the following topology:

```
PC (linux :3) -> USB-UART bridge -> ATmega328p -> (I2C bus) -> 24AA01
```

Example circuit:

***TODO** (just read datasheets smh my head)

## Usage

This project depends on `avr-g++`, `avr-objcpy` and `avrdude`. `a328p-24aa01-flasher` is also compiled with `-D_GNU_SOURCE`.

First step is to modify the first lines of [makefile](<makefile>) to match Your hardware setup (MCU clock, your programmer, etc.).

Second step, is running `make` in root of the project, and fixing my terrible code. This will (hopefully) compile all binaries, and attempt to upload the `a328p-24aa01-loader.hex` onto MCU using `avrdude`. You can also run `make upload`, to flash "manually".

With the `a328p-24aa01-loader.hex` on Your Atmega, the only thing left is to run `a328p-24aa01-flasher` executable, with path to your USB-UART bridge (`/dev/ttyUSB*` probably) and path to your binary file. Software should do the rest.


