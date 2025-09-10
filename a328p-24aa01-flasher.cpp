#include <fcntl.h>
#include <sys/sendfile.h>
#include <termios.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>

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
tty_command (int ttyfd, char kind, uint8_t twi_addr, uint8_t mem_addr, uint8_t len)
{
    // TODO: accept TWI address
    uint8_t command[] = { (uint8_t)kind, twi_addr, mem_addr, len };
    // command[4] = calculate_xor (command, 4);

    if (write_bytes (ttyfd, command, sizeof (command)) < 0)
    {
        perror ("write(TTY-FD)");
        return 0;
    }

    // Read ACK/NACK
    uint8_t b;
    if (read_bytes (ttyfd, &b, 1) < 0)
    {
        perror ("read(TTY-FD)");
        return 0;
    }

    switch (b)
    {
    case ASCII_ACK:
        break;
    case ASCII_NACK:
        if (read_bytes (ttyfd, &b, 1) < 0) // Reason (1-byte, errno like)
        {
            perror ("read(TTY-FD)");
            return 0;
        }

        // TODO: Write error string instead of error code
        fprintf (stderr, "Received NACK with error 0x%02X\n", b);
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

int
main (int argc, char *argv[])
{
    if (argc < 3)
    {
        fprintf (stderr, "Usage: %s TTY-PATH BIN-PATH\n", argv[0]);
        return 1;
    }

    const char *tty_path = argv[1];
    const char *bin_path = argv[2];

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

    if (bin_len > UINT8_MAX)
    {
        fprintf (stderr, "Binary file to large to flash");
        goto main_deinit_all;
    }

    { // attempt to write BIN-FP contents to TTY-FD
        int result = tty_command (ttyfd, 'w', 0x50, 0x00, bin_len);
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
        read_bytes(ttyfd, ack, 2);
        if (ack[0] != ASCII_ACK)
        {
            fprintf(stderr, "%s did not acknowledge write\n", tty_path);
            goto main_deinit_all;
        } else if (ack[1] != bin_len)
        {
            fprintf(stderr, "ACK data length mismatch\n");
            goto main_deinit_all;
        }

        fprintf (stdout, "%lu bytes written from %s to %s. Verifying...\n", n, bin_path, tty_path);
    }

    { // verify written bytes
        int result = tty_command (ttyfd, 'r', 0x50, 0x00, bin_len);
        if (result < 0)
        {
            perror ("TTY-COMMAND(READ)");
            goto main_deinit_all;
        }
        else if (result == 0)
            goto main_deinit_all;

        // Compare file and stream
        // This is a crude approach, but works with small bin-files.

        uint8_t *remote_data = new uint8_t[bin_len];
        uint8_t *bin_data = new uint8_t[bin_len];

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
        delete[] remote_data;
        delete[] bin_data;
    }

    retval = 0;
main_deinit_all:
    fclose (binfp);
    close (ttyfd);
    return retval;
}
