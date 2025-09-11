#ifndef _EEPROM_H
#define _EEPROM_H

#include <stdint.h>

struct eeprom_definition
{
    const char* name;
    uint16_t capacity_bytes;
    uint8_t address_width_bytes;
    uint8_t page_write_time_ms;
    uint8_t page_size_bytes;
    union
    {
        uint8_t flags;
        struct
        {
            uint8_t wp_present : 1;
            uint8_t wp_active_high : 1;
            uint8_t __reserved : 6;
        };
    };
};

#endif
