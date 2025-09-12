#include "mcu.h"

#define ASCII_CHAR_ACK 0x06
#define ASCII_CHAR_NACK 0x15

/*
'p' - ping failed
'c' - invalid command
'o' - read/write out of eeprom address bounds
*/

static uint8_t local_buf[STREAM_CHUNK_SIZE];

static char
loader_do_command (void)
{
    if (mcu_state_get () != MCU_STATE_COMMAND_READY)
        return -'s';

    mcu_state_set (MCU_STATE_BUSY_COMMAND);

    uint8_t cmd;
    uart_rx (&cmd, sizeof (cmd));

    switch (cmd)
    {
    case 'c': {
        uint8_t data[6];
        uart_rx (data, sizeof (data));

        eeprom_config.name = 0;
        eeprom_config.capacity_bytes = (data[1] << 8) | (data[0]);
        eeprom_config.address_width_bytes = data[2];
        eeprom_config.page_write_time_ms = data[3];
        eeprom_config.page_size_bytes = data[4];
        eeprom_config.flags = data[5];

        data[0] = ASCII_CHAR_ACK;
        uart_tx (data, sizeof (uint8_t));

        return 0;
    }
    case 'p': {
        uint8_t buf;
        uart_rx (&buf, sizeof (buf));

        if (!eeprom_detect (buf))
            return -'p';

        buf = ASCII_CHAR_ACK;
        uart_tx (&buf, sizeof (buf));

        return 0;
    }
    case 'r':
        mcu_state_set (MCU_STATE_BUSY_READING);
        break;
    case 'w':
        mcu_state_set (MCU_STATE_BUSY_WRITING);
        break;
    default:
        return -'c';
    }

    uint8_t data[5];
    uart_rx (data, sizeof (data));

    uint8_t twi_addr = data[0];
    uint16_t mem_addr = data[1] | (data[2] << 8);
    uint16_t count = data[3] | (data[4] << 8);

    if (!eeprom_detect (twi_addr))
        return -'p';
    if (mem_addr + count > eeprom_config.capacity_bytes)
        return -'o';

    data[0] = ASCII_CHAR_ACK;
    uart_tx (data, 1);

#ifndef STREAM_CHUNK_SIZE
#warning "STREAM_CHUNK_SIZE not set. Using default value of 64."
#define STREAM_CHUNK_SIZE 64
#endif

    uint16_t remaining = count;

    switch (mcu_state_get ())
    {
    case MCU_STATE_BUSY_READING: {

        while (remaining > 0)
        {
            uint16_t this_chunk = remaining > sizeof (local_buf) ? sizeof (local_buf) : remaining;
            eeprom_read (twi_addr, mem_addr, local_buf, this_chunk);
            uart_tx (local_buf, this_chunk);
            mem_addr = mem_addr + this_chunk;
            remaining -= this_chunk;
        }
    }
    break;
    case MCU_STATE_BUSY_WRITING: {

        while (remaining > 0)
        {
            uint16_t want = remaining > sizeof (local_buf) ? sizeof (local_buf) : remaining;
            uart_rx (local_buf, want);
            eeprom_write (twi_addr, mem_addr, local_buf, want);
            mem_addr = mem_addr + want;
            remaining -= want;
        }

        local_buf[0] = ASCII_CHAR_ACK;
        local_buf[1] = count;
        uart_tx (local_buf, 2 * sizeof (uint8_t));
    }
    break;
    default:
        mcu_state_set (MCU_STATE_PANIC);
        return -'k';
    }

    return 0;
}

int
main (void)
{
    mcu_init ();

    while (mcu_state_get () != MCU_STATE_PANIC)
    {
        if (mcu_state_get () == MCU_STATE_COMMAND_READY)
        {
            char result = loader_do_command ();
            if (result < 0)
            {
                uint8_t response[] = { ASCII_CHAR_NACK, (uint8_t)-result };
                uart_tx (response, sizeof (response));
            }
            mcu_state_set (MCU_STATE_WAITING_FOR_COMMAND);
        }

        mcu_delay_us (1000);
    }

    uart_tx ((uint8_t *)"PANIC", 5);

    while (1)
    {
        mcu_panic ();
    }
}
