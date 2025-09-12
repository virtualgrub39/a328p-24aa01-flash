#include "../mcu.h"
#include <avr/interrupt.h>
#include <avr/io.h>
#include <stdbool.h>
#include <stdint.h>
#include <util/atomic.h>
#include <util/delay.h>

#define HB(dword) ((uint8_t)((dword) >> 8))
#define LB(dword) ((uint8_t)((dword) & 0xFF))

#define BAUD 9600
#define UBRR_VAL (F_CPU / 16 / BAUD - 1)
#define USART_BUF_SIZE 16
#define USART_BUF_MASK (USART_BUF_SIZE - 1)

volatile uint8_t mcu_state = MCU_STATE_WAITING_FOR_COMMAND;
volatile struct eeprom_definition eeprom_config;

static volatile uint8_t rx_buf[USART_BUF_SIZE];
static volatile uint8_t rx_head = 0;
static volatile uint8_t rx_tail = 0;

static volatile uint8_t tx_buf[USART_BUF_SIZE];
static volatile uint8_t tx_head = 0;
static volatile uint8_t tx_tail = 0;

static inline void uart_enable_udrie(void)
{
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        UCSRB |= (1 << UDRIE);
    }
}
static inline void uart_disable_udrie(void)
{
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        UCSRB &= ~(1 << UDRIE);
    }
}

static void
uart_init (uint16_t ubrr)
{
    UCSRA = 0; // normal speed, clear flags

    // baud //
    UBRRH = HB (ubrr);
    UBRRL = LB (ubrr);

    UCSRB = (1 << RXEN) | (1 << TXEN)    // enable receiver and transmitter
            | (1 << RXCIE);              // enable receive interrupt
    UCSRC = (1 << UCSZ1) | (1 << UCSZ0); // frame: 8N1, no parity
}

void
mcu_init (void)
{
    uart_init (UBRR_VAL);
    sei ();
}

void
mcu_panic (void)
{
    cli ();
    while (1)
        ;
}

void
mcu_delay_us (uint16_t us)
{
    if (us == 0)
        return;

    // number of CPU cycles to burn
    uint32_t cycles = (uint32_t)F_CPU * (uint32_t)us / 1000000UL;
    if (cycles == 0)
    {
        while (us--)
            _delay_us (1);
        return;
    }

    uint32_t loops = cycles / 4;
    uint16_t chunk;

    while (loops)
    {
        if (loops >= 65536UL)
        {
            chunk = 0;
            loops -= 65536UL;
        }
        else
        {
            chunk = (uint16_t)loops;
            loops = 0;
        }
        _delay_loop_2 (chunk);
    }

    while (us--)
        _delay_us (1);
}

static inline uint8_t
uart_deq (uint8_t *c)
{
    uint8_t h, t;
    ATOMIC_BLOCK (ATOMIC_RESTORESTATE)
    {
        h = rx_head;
        t = rx_tail;
        if (h == t)
            return 1;
        *c = rx_buf[t];
        rx_tail = (uint8_t)((t + 1) & USART_BUF_MASK);
    }
    return 0;
}

static inline uint8_t uart_enq(uint8_t c)
{
    uint8_t next;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        next = (uint8_t)((tx_head + 1) & USART_BUF_MASK);
        if (next == tx_tail)
            return 1; /* full */
        tx_buf[tx_head] = c;
        tx_head = next;
        UCSRB |= (1 << UDRIE);
    }
    return 0;
}

void
uart_tx (const uint8_t *src, uint16_t len)
{
    uint16_t i = 0;
    do
    {
        if (uart_enq (src[i]))
        {
            _delay_us (50);
            continue;
        }
        ++i;
    } while (i < len);
}

void
uart_rx (uint8_t *dest, uint16_t count)
{
    uint16_t i = 0;
    do
    {
        if (uart_deq (dest + i))
        {
            _delay_us (50);
            continue;
        }
        ++i;
    } while (i < count);
}

void
eeprom_write (uint8_t i2c_addr, uint8_t mem_addr, const uint8_t *src, uint16_t count)
{
    (void)i2c_addr;
    (void)mem_addr;
    (void)src;
    (void)count;
}

void
eeprom_read (uint8_t i2c_addr, uint8_t mem_addr, uint8_t *dest, uint16_t count)
{
    (void)i2c_addr;
    (void)mem_addr;

    for (uint16_t i = 0; i < count; ++i)
        dest[i] = i;
}

bool
eeprom_detect (uint8_t i2c_addr)
{

    return true;
}

ISR (USART_UDRE_vect)
{
    if (tx_tail == tx_head)
        uart_disable_udrie();
    else
    {
        UDR = tx_buf[tx_tail];
        tx_tail = (uint8_t)((tx_tail + 1) & USART_BUF_MASK);
    }
}

ISR (USART_RX_vect)
{
    uint8_t c = UDR;
    uint8_t next_head = (rx_head + 1) & USART_BUF_MASK;

    if (next_head != rx_tail)
    {
        rx_buf[rx_head] = c;
        rx_head = next_head;

        ATOMIC_BLOCK (ATOMIC_RESTORESTATE)
        {
            if (mcu_state == MCU_STATE_WAITING_FOR_COMMAND)
                mcu_state = MCU_STATE_COMMAND_READY;
        }
    }
}

uint8_t mcu_state_get(void)
{
    uint8_t state;
    ATOMIC_BLOCK (ATOMIC_RESTORESTATE)
    {
        state = mcu_state;
    }
    return state;
}
void mcu_state_set(uint8_t state)
{
    ATOMIC_BLOCK (ATOMIC_RESTORESTATE)
    {
        mcu_state = state;
    }
}
