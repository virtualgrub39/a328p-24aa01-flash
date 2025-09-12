#include <fcntl.h>
#include <getopt.h>
#include <sys/sendfile.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eeprom/eeprom_defs.h"

#define ASCII_ACK 0x06
#define ASCII_NACK 0x15

static inline long
file_get_size (FILE *fp)
{
    if (fseek (fp, 0, SEEK_END) < 0)
        return -1;

    long len_ul;

    if ((len_ul = ftell (fp)) < 0)
        return -1;

    if (fseek (fp, 0, SEEK_SET) < 0)
        return -1;

    return len_ul;
}

static inline ssize_t
read_bytes (int fd, uint8_t *dest, size_t len)
{
    size_t read_n = 0;
    do
    {
        ssize_t n = read (fd, dest + read_n, len - read_n);
        if (n == 0)
        {
            errno = ENETDOWN;
            return -1;
        }
        else if (n < 0)
            return -1;

        read_n += n;
    } while (read_n < len);

    return read_n;
}

static inline ssize_t
read_file_bytes (FILE *fp, uint8_t *dest, size_t len)
{
    size_t n = fread (dest, 1, len, fp);
    if (n <= len)
    {
        if (feof (fp))
            return n;
        if (ferror (fp))
            return -1;
    }
    return n;
}

static inline ssize_t
write_bytes (int fd, const uint8_t *src, size_t len)
{
    size_t write_n = 0;

    do
    {
        ssize_t n = write (fd, src + write_n, len - write_n);
        if (n <= 0)
            return -1;
        write_n += n;
    } while (write_n < len);

    return write_n;
}

ssize_t
copy_file_to_tty (int ttyfd, FILE *binfp, size_t len)
{
    uint8_t buf[1024];
    size_t total = 0;

    while (total < len)
    {
        size_t to_read = len - total;
        if (to_read > sizeof (buf))
            to_read = sizeof (buf);

        ssize_t n = fread (buf, 1, to_read, binfp);
        if (n <= 0)
            break;

        ssize_t w = write (ttyfd, buf, n);
        if (w < 0)
            return -1;

        total += w;
    }
    return total;
}

static int
tty_command (int ttyfd, const uint8_t *command, size_t len)
{
    if (write_bytes (ttyfd, command, len) < 0)
        return -1;

    // Read ACK/NACK
    uint8_t b;
    if (read_bytes (ttyfd, &b, 1) < 0)
        return -1;

    switch (b)
    {
    case ASCII_ACK:
        break;
    case ASCII_NACK:
        if (read_bytes (ttyfd, &b, 1) < 0)
        {
            perror ("read(TTY-FD)");
            return 0;
        }
        if (b == 'c')
        {
            if (read_bytes (ttyfd, &b, 1) < 0)
            {
                perror ("read(TTY-FD)");
                return 0;
            }

            fprintf(stderr, "Invalid command: 0x%02X\n", b);
        } else
            fprintf (stderr, "Received NACK with error '%c'\n", b);
        return 0;
    default:
        fprintf (stderr, "Invalid MCU response: 0x%02X\n", b);
        return 0;
    }

    return 1;
}

int
tty_open (const char *path)
{
    int fd = open (path, O_RDWR | O_NOCTTY | O_SYNC);
    if (fd < 0)
        return -1;

    int flags = fcntl (fd, F_GETFL, 0);
    if (flags != -1)
        fcntl (fd, F_SETFL, flags & ~O_NONBLOCK);
    return fd;
}

bool
tty_configure_frame (int fd)
{
    struct termios tty;
    if (tcgetattr (fd, &tty) != 0)
        return false;

    // Set baudrate
    cfsetospeed (&tty, B9600);
    cfsetispeed (&tty, B9600);

    tty.c_cflag &= ~PARENB; // no parity
    tty.c_cflag &= ~CSTOPB; // 1 stop bit
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;    // 8 bits per byte
    tty.c_cflag |= CLOCAL; // ignore modem control lines
    tty.c_cflag |= CREAD;  // enable reading

    // Disable canonical mode, echo, signals
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);

    // Raw input, disable software flow control and CR-to-NL mapping
    tty.c_iflag &= ~(IXON | IXOFF | IXANY | ICRNL | INLCR);

    // Raw output
    tty.c_oflag &= ~OPOST;

    tty.c_cc[VMIN] = 0;   // return as soon as any data is available
    tty.c_cc[VTIME] = 10; // 1.0 seconds read timeout (deciseconds)

    // Flush and apply
    tcflush (fd, TCIFLUSH);
    if (tcsetattr (fd, TCSANOW, &tty) != 0)
        return false;
    return true;
}

void
diff_buffers (const uint8_t *local, const uint8_t *remote, size_t len)
{
    size_t diff_count = 0;

    for (size_t i = 0; i < len; i++)
    {
        if (local[i] != remote[i])
        {
            if (diff_count == 0)
                printf ("Differences found:\n");

            printf ("  offset 0x%04zx: (local) 0x%02x != (remote) 0x%02x\n", i, local[i], remote[i]);
            diff_count++;
        }
    }

    if (diff_count == 0)
    {
        printf ("Buffers are identical (%zu bytes).\n", len);
    }
    else
    {
        printf ("Total differences: %zu\n", diff_count);
    }
}

void
usage (const char *progname)
{
    fprintf (stdout, "Usage: %s <FLAGS> <ARGS>\n", progname);
    fprintf (stdout, "FLAGS:\n");
    fprintf (stdout, "\t-h, --help        - display this message\n");
    fprintf (stdout, "\t-l, --eeprom-list - list all supported eeprom models\n");
    fprintf (stdout, "ARGS:\n");
    fprintf (stdout, "\t-t, --tty <PATH-TO-TTY>  - set path to UART-USB bridge connected to MCU\n");
    fprintf (stdout, "\t-b, --bin <PATH-TO-BIN>  - set path to binary file, that will be flashed to EEPROM\n");
    fprintf (stdout, "\t-e, --eeprom <MODEL>     - set model of eeprom\n");
}

void
eeprom_list (void)
{
    fprintf (stdout, "List of supported eeprom models:\n");

    for (size_t i = 0; i < eeprom_defs_count; ++i)
    {
        fprintf (stdout, "\t%s\n", eeprom_defs[i].name);
    }
}

static const struct option lopts[] = {
    { "help", no_argument, NULL, 'h' },        { "tty", required_argument, NULL, 't' },
    { "bin", required_argument, NULL, 'b' },   { "eeprom", required_argument, NULL, 'e' },
    { "eeprom-list", no_argument, NULL, 'l' }, { NULL, 0, NULL, 0 },
};


int
main (int argc, char *argv[])
{

    char *tty_path = NULL;
    char *bin_path = NULL;
    char *eeprom_model = NULL;

    int ch;
    const char *optstr = "hlt:b:e:";

    while ((ch = getopt_long (argc, argv, optstr, lopts, NULL)) != -1)
    {
        switch (ch)
        {
        case 't':
            tty_path = optarg;
            break;
        case 'b':
            bin_path = optarg;
            break;
        case 'e':
            eeprom_model = optarg;
            break;
        case 'h':
            usage (argv[0]);
            return 0;
        case 'l':
            eeprom_list ();
            return 0;
        case '?':
            fprintf (stderr, "Unknown option: %s\n", argv[optind]);
            return 1;
        case ':':
            fprintf (stderr, "Missing argument to option %s\n", argv[optind]);
            return 1;
        default:
            fprintf(stderr, "?[%i]: %s\n",optind,  argv[optind]);
            return 1;
        }
    }

    if (!tty_path)
    {
        fprintf (stderr, "Missing argument: tty\n");
        return 1;
    }

    if (!bin_path)
    {
        fprintf (stderr, "Missing argument: bin\n");
        return 1;
    }

    if (!eeprom_model)
    {
        fprintf (stderr, "Missing argument: eeprom\n");
        return 1;
    }

    ssize_t eeprom_model_idx = -1;
    for (size_t i = 0; i < eeprom_defs_count; ++i)
    {
        if (strcmp (eeprom_model, eeprom_defs[i].name) == 0)
        {
            eeprom_model_idx = i;
            break;
        }
    }

    if (eeprom_model_idx == -1)
    {
        fprintf (stderr,
                 "Unknown eeprom model: %s\n"
                 "Use --eeprom-list to print list of supported devices\n",
                 eeprom_model);
        return 1;
    }

    int ttyfd = tty_open (tty_path);
    if (ttyfd < 0)
    {
        perror ("tty_open(TTY-PATH)");
        return 1;
    }

    if (!tty_configure_frame (ttyfd))
    {
        perror ("tty_configure_frame");
        close (ttyfd);
        return 1;
    }

    FILE *binfp = fopen (bin_path, "rb");
    if (!binfp)
    {
        perror ("fopen(BIN-PATH)");
        close (ttyfd);
        return 1;
    }

    int retval = 1;

    long bin_len = file_get_size (binfp);
    if (bin_len < 0)
    {
        perror ("file_get_size(BIN-FP)");
        goto main_deinit_all;
    }

    if (bin_len > UINT16_MAX)
    {
        fprintf (stderr, "Binary file to large to flash\n");
        goto main_deinit_all;
    }

    fprintf(stdout, "Setting parameters for %s... ", eeprom_model);
    fflush(stdout);

    { // upload eeprom config
        uint8_t command[] = {
            'c',
            eeprom_defs[eeprom_model_idx].capacity_bytes,
            (uint8_t)(eeprom_defs[eeprom_model_idx].capacity_bytes >> 8),
            eeprom_defs[eeprom_model_idx].address_width_bytes,
            eeprom_defs[eeprom_model_idx].page_write_time_ms,
            eeprom_defs[eeprom_model_idx].page_size_bytes,
            eeprom_defs[eeprom_model_idx].flags,
        };

        int result = tty_command (ttyfd, command, sizeof (command));
        if (result < 0)
        {
            perror ("TTY-COMMAND");
            goto main_deinit_all;
        }
        else if (result == 0)
            goto main_deinit_all;
    }

    fprintf(stdout, "done\n");
    fprintf(stdout, "Writing %lu bytes to %s...", bin_len, tty_path);
    fflush(stdout);

    { // attempt to write BIN-FP contents to TTY-FD
        uint8_t command[] = { 'w', 0x50, 0x00, 0x00, bin_len, (bin_len >> 8) };

        int result = tty_command (ttyfd, command, sizeof (command));

        if (result < 0)
        {
            perror ("TTY-COMMAND(READ)");
            goto main_deinit_all;
        }
        else if (result == 0)
            goto main_deinit_all;

        ssize_t n = copy_file_to_tty (ttyfd, binfp, bin_len);
        if (n < 0)
        {
            perror ("sendfile(BIN-FP -> TTY-FD)");
            goto main_deinit_all;
        }
        else if (n == 0)
        {
            fprintf (stderr, "Failed to send any bytes to %s\n", tty_path);
            goto main_deinit_all;
        }
        else if (n != bin_len)
        {
            fprintf (stderr, "Could not write all of the %s to %s\n", bin_path, tty_path);
            goto main_deinit_all;
        }

        uint8_t ack[2];
        read_bytes (ttyfd, ack, 2);
        if (ack[0] != ASCII_ACK)
        {
            fprintf (stderr, "%s did not acknowledge write (0x%02X), error: %c\n", tty_path, ack[0], ack[1]);
            goto main_deinit_all;
        }
        else if (ack[1] != bin_len)
        {
            fprintf (stderr, "ACK data length mismatch\n");
            goto main_deinit_all;
        }

        fprintf(stdout, "done\n");
        fprintf (stdout, "%lu bytes written from %s to %s. Verifying...\n", n, bin_path, tty_path);
    }

    { // verify written bytes
        uint8_t command[] = { 'r', 0x50, 0x00, 0x00, bin_len, (bin_len >> 8) };
        int result = tty_command (ttyfd, command, sizeof (command));
        if (result < 0)
        {
            perror ("TTY-COMMAND(READ)");
            goto main_deinit_all;
        }
        else if (result == 0)
            goto main_deinit_all;

        // Compare file and stream
        // This is a crude approach, but works with small bin-files.

        uint8_t *remote_data = malloc (bin_len);
        uint8_t *bin_data = malloc (bin_len);

        if (read_bytes (ttyfd, remote_data, bin_len) < 0)
        {
            perror ("read(TTY-FD)");
            goto verify_cleanup;
        }

        rewind (binfp);

        if (read_file_bytes (binfp, bin_data, bin_len) < 0)
        {
            perror ("read(BIN-FP)");
            goto verify_cleanup;
        }

        diff_buffers (bin_data, remote_data, bin_len);

    verify_cleanup:
        free (remote_data);
        free (bin_data);
    }

    retval = 0;
main_deinit_all:
    fclose (binfp);
    close (ttyfd);
    return retval;
}
