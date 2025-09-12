#define USART_BUF_SIZE 128
#define USART_BUF_MASK (USART_BUF_SIZE - 1)

#include "../mcu.h"
#include <avr/interrupt.h>
#include <avr/io.h>
#include <stdint.h>
#include <util/atomic.h>
#include <util/delay.h>
#include <stdbool.h>

#define BAUD 9600
#define UBRR_VAL (F_CPU / 16 / BAUD - 1)
#define I2C_BUS_FREQ 100000

#define TWI_START 0x08          // START condition transmitted
#define TWI_REP_START 0x10      // Repeated START condition transmitted
#define TWI_SLA_W_ACK 0x18      // SLA+W transmitted, ACK received
#define TWI_SLA_W_NACK 0x20     // SLA+W transmitted, NACK received
#define TWI_DATA_ACK 0x28       // Data transmitted, ACK received
#define TWI_DATA_NACK 0x30      // Data transmitted, NACK received
#define TWI_SLA_R_ACK 0x40      // SLA+R transmitted, ACK received
#define TWI_SLA_R_NACK 0x48     // SLA+R transmitted, NACK received
#define TWI_DATA_RECV_ACK 0x50  // Data received, ACK returned
#define TWI_DATA_RECV_NACK 0x58 // Data received, NACK returned

volatile uint8_t mcu_state;
volatile struct eeprom_definition eeprom_config;

static volatile uint8_t rx_buf[USART_BUF_SIZE];
static volatile uint8_t rx_head = 0;
static volatile uint8_t rx_tail = 0;

static volatile uint8_t tx_buf[USART_BUF_SIZE];
static volatile uint8_t tx_head = 0;
static volatile uint8_t tx_tail = 0;

static inline void
usart0_init (uint16_t ubrr)
{
    UCSR0A &= ~(1 << U2X0);               /* Asynchronous Normal Mode */
    UBRR0H = (uint8_t)(ubrr >> 8);        /* Baud-rate hb */
    UBRR0L = (uint8_t)(ubrr);             /* Baud-rate lb */
    UCSR0B = (1 << RXEN0) | (1 << TXEN0); /* Enable receiver and transmitter */

    UCSR0B |= (1 << RXCIE0);  /* Enable receive interrupt */
    UCSR0B &= ~(1 << UDRIE0); /* Disable UDRE until we have data */

    UCSR0C = (1 << UCSZ01) | (1 << UCSZ00); /* 8-bit frame, 1 stop bit */
}

static inline void
twi_init (void)
{
    TWSR = 0; // prescaler = 1
    TWBR = ((F_CPU / I2C_BUS_FREQ) - 16) / 2;
}

void
mcu_init (void)
{
    usart0_init (UBRR_VAL);
    twi_init ();
    sei ();
}

void
mcu_panic (void)
{
    cli ();
    while (1)
        ;
}

void mcu_delay_us(uint16_t us)
{
    if (us == 0) return;

    // number of CPU cycles to burn
    uint32_t cycles = (uint32_t)F_CPU * (uint32_t)us / 1000000UL;
    if (cycles == 0) {
        while (us--) _delay_us(1);
        return;
    }

    uint32_t loops = cycles / 4;
    uint16_t chunk;

    while (loops) {
        if (loops >= 65536UL) {
            chunk = 0;
            loops -= 65536UL;
        } else {
            chunk = (uint16_t)loops;
            loops = 0;
        }
        _delay_loop_2(chunk);
    }

    while (us--) _delay_us(1);
}

static inline uint8_t
usart_tx_enqueue (uint8_t c)
{
    uint8_t next;
    ATOMIC_BLOCK (ATOMIC_RESTORESTATE)
    {
        next = (uint8_t)((tx_head + 1) & USART_BUF_MASK);
        if (next == tx_tail)
            return 1; /* full */
        tx_buf[tx_head] = c;
        tx_head = next;
        UCSR0B |= (1 << UDRIE0); // enable interrupt
    }
    return 0;
}

void
uart_tx (const uint8_t *src, uint16_t len)
{
    uint16_t i = 0;
    while (i < len)
    {
        if (usart_tx_enqueue (src[i]) == 0)
        {
            i++;
            continue;
        }
        _delay_us(10);
    }
}

static inline uint8_t
usart_rx_dequeue (uint8_t *c)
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

void
uart_rx (uint8_t *dest, uint16_t count)
{
    uint16_t got = 0;
    while (got < count)
    {
        while (usart_rx_dequeue (&dest[got]))
            _delay_us(10);
        got++;
    }
}

static inline void
twi_start (uint8_t addr)
{
    TWCR = (1 << TWSTA) | (1 << TWEN) | (1 << TWINT);
    while (!(TWCR & (1 << TWINT)))
        ;
    TWDR = addr;
    TWCR = (1 << TWEN) | (1 << TWINT);
    while (!(TWCR & (1 << TWINT)))
        ;
}

static inline void
twi_stop (void)
{
    TWCR = (1 << TWSTO) | (1 << TWEN) | (1 << TWINT);
}

static inline void
twi_write_sync (uint8_t data)
{
    TWDR = data;
    TWCR = (1 << TWEN) | (1 << TWINT);
    while (!(TWCR & (1 << TWINT)))
        ;
}

static inline uint8_t
twi_read_sync (uint8_t ack)
{
    TWCR = (1 << TWEN) | (1 << TWINT) | (ack ? (1 << TWEA) : 0);
    while (!(TWCR & (1 << TWINT)))
        ;
    return TWDR;
}

void
eeprom_write (uint8_t i2c_addr, uint8_t mem_addr, const uint8_t *src, uint16_t count)
{
    while (count > 0)
    {
        uint8_t page_offset = mem_addr & 0x07;
        uint8_t space_in_page = eeprom_config.page_size_bytes - page_offset;
        uint8_t to_write = (count < space_in_page) ? count : space_in_page;

        twi_start ((count << 1) | 0);
        twi_write_sync (mem_addr);

        for (uint8_t i = 0; i < to_write; i++)
            twi_write_sync (*src++);

        twi_stop ();
        mcu_delay_us(eeprom_config.page_write_time_ms);

        mem_addr += to_write;
        count -= to_write;
    }
}

void
eeprom_read (uint8_t i2c_addr, uint8_t mem_addr, uint8_t *dest, uint16_t count)
{
    twi_start ((i2c_addr << 1) | 0);
    twi_write_sync (mem_addr);

    twi_start ((i2c_addr << 1) | 1);
    for (uint8_t i = 0; i < count; i++)
        dest[i] = twi_read_sync (i < count - 1); // ACK for all but last
    twi_stop ();
}

static inline bool
twi_start_check (uint8_t addr)
{
    TWCR = (1 << TWSTA) | (1 << TWEN) | (1 << TWINT);
    while (!(TWCR & (1 << TWINT)))
        ;
    TWDR = addr;
    TWCR = (1 << TWEN) | (1 << TWINT);
    while (!(TWCR & (1 << TWINT)))
        ;

    uint8_t status = TWSR & 0xF8;
    return ((addr & 1) == 0) ? (status == TWI_SLA_W_ACK) : (status == TWI_SLA_R_ACK);
}

bool
eeprom_detect (uint8_t i2c_addr)
{
    uint8_t present = twi_start_check ((i2c_addr << 1) | 0);
    twi_stop ();
    return present;
}

ISR (USART_UDRE_vect)
{
    if (tx_tail == tx_head)
    {
        UCSR0B &= ~(1 << UDRIE0);
    }
    else
    {
        UDR0 = tx_buf[tx_tail];
        tx_tail = (uint8_t)((tx_tail + 1) & USART_BUF_MASK);
    }
}

ISR (USART_RX_vect)
{
    uint8_t c = UDR0;
    uint8_t next = (uint8_t)((rx_head + 1) & USART_BUF_MASK);
    if (next == rx_tail) // drop
        return;
    rx_buf[rx_head] = c;
    rx_head = next;

    if (mcu_state == MCU_STATE_WAITING_FOR_COMMAND)
        mcu_state = MCU_STATE_COMMAND_READY;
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
