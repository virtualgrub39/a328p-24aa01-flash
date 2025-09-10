#include <avr/interrupt.h>
#include <avr/io.h>
#include <string.h>
#include <util/atomic.h>
#include <util/delay.h>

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

#define BAUD 9600
#define I2C_BUS_FREQ 100000

#define ASCII_ACK 0x06
#define ASCII_NACK 0x15

#define USART_BUF_SIZE 128
#define USART_BUF_MASK (USART_BUF_SIZE - 1)

#define STREAM_CHUNK_SIZE 64
#define EEPROM_PAGE_SIZE 8

static volatile enum {
    STATE_WAITING_FOR_COMMAND,
    STATE_READING,
    STATE_WRITING,
} state
    = STATE_WAITING_FOR_COMMAND;

static volatile uint8_t cmd_buf[4];
static volatile uint8_t cmd_count = 0;
static volatile uint8_t cmd_ready = 0;

static volatile uint8_t rx_buf[USART_BUF_SIZE];
static volatile uint8_t rx_head = 0;
static volatile uint8_t rx_tail = 0;
static volatile uint8_t rx_overflow = 0;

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

static inline uint16_t
usart_rx_available (void)
{
    uint8_t h, t;
    ATOMIC_BLOCK (ATOMIC_RESTORESTATE)
    {
        h = rx_head;
        t = rx_tail;
    }
    return (uint8_t)((h - t) & USART_BUF_MASK);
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

static void
usart_rx_blocking_read (uint8_t *buf, uint16_t len)
{
    uint16_t got = 0;
    while (got < len)
    {
        while (usart_rx_dequeue (&buf[got]))
        {
            ; // TODO: Sleep mode here?
        }
        got++;
    }
}

static inline uint16_t
usart_tx_free_space (void)
{
    uint8_t h, t;
    ATOMIC_BLOCK (ATOMIC_RESTORESTATE)
    {
        h = tx_head;
        t = tx_tail;
    }
    return (uint16_t)((t - h - 1) & USART_BUF_MASK); /* space left */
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

static void
usart_tx_enqueue_blocking (const uint8_t *buf, uint16_t len)
{
    uint16_t i = 0;
    while (i < len)
    {
        if (usart_tx_enqueue (buf[i]) == 0)
        {
            i++;
            continue;
        }
        // TODO: Sleep?
    }
}

static inline void
twi_init (void)
{
    TWSR = 0; // prescaler = 1
    TWBR = ((F_CPU / I2C_BUS_FREQ) - 16) / 2;
}

// Returns true if device ACKed, false if NACKed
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

static bool
twi_device_present (uint8_t device_addr)
{
    uint8_t present = twi_start_check ((device_addr << 1) | 0);
    twi_stop ();
    return present;
}

static uint8_t
remote_eeprom_read (uint8_t twi_addr, uint8_t mem_addr)
{
    uint8_t data;

    twi_start ((twi_addr << 1) | 0);
    twi_write_sync (mem_addr);
    twi_start ((twi_addr << 1) | 1);
    data = twi_read_sync (0);
    twi_stop ();

    return data;
}

void
remote_eeprom_read_bytes (uint8_t twi_addr, uint8_t mem_addr, uint8_t *buf, uint8_t len)
{
    twi_start ((twi_addr << 1) | 0);
    twi_write_sync (mem_addr);

    twi_start ((twi_addr << 1) | 1);
    for (uint8_t i = 0; i < len; i++)
        buf[i] = twi_read_sync (i < len - 1); // ACK for all but last
    twi_stop ();
}

static void
remote_eeprom_write (uint8_t twi_addr, uint8_t mem_addr, uint8_t v)
{
    twi_start ((twi_addr << 1) | 0);
    twi_write_sync (mem_addr);
    twi_write_sync (v);
    twi_stop ();
    _delay_ms (5);
}

void
remote_eeprom_write_bytes (uint8_t twi_addr, uint8_t mem_addr, const uint8_t *buf, uint8_t len)
{
    while (len > 0)
    {
        uint8_t page_offset = mem_addr & 0x07;
        uint8_t space_in_page = 8 - page_offset;
        uint8_t to_write = (len < space_in_page) ? len : space_in_page;

        twi_start ((twi_addr << 1) | 0);
        twi_write_sync (mem_addr);

        for (uint8_t i = 0; i < to_write; i++)
            twi_write_sync (*buf++);

        twi_stop ();
        _delay_ms (5);

        mem_addr += to_write;
        len -= to_write;
    }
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

    if (state == STATE_WAITING_FOR_COMMAND && cmd_ready == 0)
    {
        cmd_buf[cmd_count++] = c;
        if (cmd_count >= 4)
        {
            cmd_ready = 1;
            cmd_count = 0;
        }
        return;
    }

    {
        uint8_t next = (uint8_t)((rx_head + 1) & USART_BUF_MASK);
        if (next == rx_tail)
        {
            rx_overflow = 1; /* drop byte */
        }
        else
        {
            rx_buf[rx_head] = c;
            rx_head = next;
        }
    }
}

static char
do_command (void)
{
    uint8_t cmd[4];
    ATOMIC_BLOCK (ATOMIC_RESTORESTATE)
    {
        memcpy (cmd, (const void *)cmd_buf, 4);
        cmd_ready = 0;
    }

    uint8_t rw = cmd[0];
    uint8_t twi_addr = cmd[1];
    uint8_t mem_addr = cmd[2];
    uint8_t data_len = cmd[3];

    if (twi_addr > 127)
        return -'a';
    if ((uint16_t)(mem_addr + data_len) > 255 || data_len == 0)
        return -'s';

    switch (rw)
    {
    case 'r':
        state = STATE_READING;
        break;
    case 'w':
        state = STATE_WRITING;
        break;
    default:
        return -'c';
    }

    if (!twi_device_present (twi_addr))
        return -'u';

    {
        uint8_t done = ASCII_ACK;
        usart_tx_enqueue_blocking (&done, 1);
    }

    switch (rw)
    {
    case 'r': {
        uint16_t remaining = data_len;
        uint8_t local_buf[STREAM_CHUNK_SIZE];

        while (remaining > 0)
        {
            uint16_t this_chunk = remaining > STREAM_CHUNK_SIZE ? STREAM_CHUNK_SIZE : remaining;
            remote_eeprom_read_bytes (twi_addr, mem_addr, local_buf, (uint8_t)this_chunk);
            usart_tx_enqueue_blocking (local_buf, this_chunk);
            mem_addr = (uint8_t)(mem_addr + this_chunk);
            remaining -= this_chunk;
        }
    }
    break;
    case 'w': {
        uint16_t remaining = data_len;
        uint8_t local_buf[EEPROM_PAGE_SIZE * 4];

        while (remaining > 0)
        {
            uint16_t want = remaining > sizeof (local_buf) ? sizeof (local_buf) : remaining;
            usart_rx_blocking_read (local_buf, want);
            remote_eeprom_write_bytes (twi_addr, mem_addr, local_buf, (uint8_t)want);
            mem_addr = (uint8_t)(mem_addr + want);
            remaining -= want;
        }

        local_buf[0] = ASCII_ACK;
        local_buf[1] = data_len;
        usart_tx_enqueue_blocking(local_buf, 2);
    }
    }

    state = STATE_WAITING_FOR_COMMAND;
    return 0;
}

int
main (void)
{
    constexpr uint16_t ubrr = F_CPU / 16 / BAUD - 1;
    usart0_init (ubrr);
    twi_init ();
    sei ();

    while (1)
    {
        if (cmd_ready)
        {
            char result = do_command ();
            if (result < 0)
            {
                uint8_t response[] = { ASCII_NACK, (uint8_t)(-result) };
                usart_tx_enqueue_blocking (response, 2);
            }

            // cmd_ready = false;
            // state = STATE_WAITING_FOR_COMMAND;
        }

        if (rx_overflow)
        {
            rx_overflow = 0; // TODO: better handling?
        }

        _delay_ms (10);
    }
    return 0;
}
