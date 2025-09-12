#ifndef _MCU_DEFS_H
#define _MCU_DEFS_H

#include "eeprom.h"
#include <stdint.h>
#include <stdbool.h>

void mcu_init (void);
void mcu_panic (void);
void mcu_delay_us (uint16_t us);

void uart_tx (const uint8_t *src, uint16_t len);
void uart_rx (uint8_t *dest, uint16_t count);

void eeprom_write (uint8_t i2c_addr, uint8_t mem_addr, const uint8_t *src, uint16_t count);
void eeprom_read (uint8_t i2c_addr, uint8_t mem_addr, uint8_t *dest, uint16_t count);
bool eeprom_detect (uint8_t i2c_addr);

enum mcu_state
{
    MCU_STATE_WAITING_FOR_COMMAND,
    MCU_STATE_COMMAND_READY,
    MCU_STATE_BUSY_COMMAND,
    MCU_STATE_BUSY_READING,
    MCU_STATE_BUSY_WRITING,
    MCU_STATE_PANIC
};

extern volatile uint8_t mcu_state;
uint8_t mcu_state_get(void);
void mcu_state_set(uint8_t);

extern volatile struct eeprom_definition eeprom_config;

#endif
