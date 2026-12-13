/* BaseOS green power LED (work_led) control utility for Allwinner H700.
 *
 * Keeps kernel axp2202_battery in full ownership of work_led (preserving stock
 * 15% low-battery red LED cutoff, charging orange LED, and suspend/resume),
 * while allowing frontends to silence the green work LED during gameplay by
 * switching its PIO pin function between Output (0x1) and IO Disable (0x7).
 *
 * Usage:
 *   baseos-led work off      # silence green work LED (pinmux -> IO Disable)
 *   baseos-led work on       # restore green work LED (pinmux -> Output)
 *   baseos-led work status   # print current bank/pin/cfg/dat/pull
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define PIO_BASE      0x0300b000u
#define PAGE_BYTES    4096u
#define BANK_STRIDE   0x24u
#define DT_WORK_LED   "/proc/device-tree/soc@03000000/twi@0x07081400/pmu/bat-power-supply/work_led"

static uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           (uint32_t)p[3];
}

static int resolve_work_led_pin(uint32_t *out_bank, uint32_t *out_pin)
{
    uint8_t buf[28];
    int fd = open(DT_WORK_LED, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, buf, sizeof(buf));
    close(fd);
    if (n < 12)
        return -1;
    uint32_t bank = read_be32(buf + 4);
    uint32_t pin = read_be32(buf + 8);
    if (bank > 8u || pin > 31u)
        return -1;
    *out_bank = bank;
    *out_pin = pin;
    return 0;
}

static void usage(void)
{
    fprintf(stderr, "usage: baseos-led work <on|off|status>\n");
}

int main(int argc, char **argv)
{
    if (argc != 3 || strcmp(argv[1], "work") != 0) {
        usage();
        return 2;
    }

    int mode = -1; /* 0 = off, 1 = on, 2 = status */
    if (strcmp(argv[2], "off") == 0)
        mode = 0;
    else if (strcmp(argv[2], "on") == 0)
        mode = 1;
    else if (strcmp(argv[2], "status") == 0)
        mode = 2;
    else {
        usage();
        return 2;
    }

    uint32_t bank = 0, pin = 0;
    if (resolve_work_led_pin(&bank, &pin) != 0) {
        fprintf(stderr, "baseos-led: work_led not found in device tree\n");
        return 1;
    }

    int open_flags = (mode == 2 ? O_RDONLY : O_RDWR) | O_SYNC | O_CLOEXEC;
    int prot = (mode == 2) ? PROT_READ : (PROT_READ | PROT_WRITE);
    int fd = open("/dev/mem", open_flags);
    if (fd < 0) {
        perror("baseos-led: open /dev/mem");
        return 1;
    }

    volatile uint32_t *pio = mmap(NULL, PAGE_BYTES, prot, MAP_SHARED, fd, PIO_BASE);
    if (pio == MAP_FAILED) {
        perror("baseos-led: mmap");
        close(fd);
        return 1;
    }

    uint32_t bank_off = bank * BANK_STRIDE;
    uint32_t cfg_idx  = (bank_off + (pin / 8u) * 4u) / 4u;
    uint32_t cfg_sh   = (pin % 8u) * 4u;
    uint32_t dat_idx  = (bank_off + 0x10u) / 4u;
    uint32_t pull_idx = (bank_off + 0x1cu + (pin / 16u) * 4u) / 4u;
    uint32_t pull_sh  = (pin % 16u) * 2u;

    if (mode == 0) {
        uint32_t cfg = pio[cfg_idx];
        cfg = (cfg & ~(0xfu << cfg_sh)) | (0x7u << cfg_sh); /* IO Disable */
        pio[cfg_idx] = cfg;
    } else if (mode == 1) {
        uint32_t cfg = pio[cfg_idx];
        cfg = (cfg & ~(0xfu << cfg_sh)) | (0x1u << cfg_sh); /* Output */
        pio[cfg_idx] = cfg;
    } else {
        uint32_t cfg  = (pio[cfg_idx] >> cfg_sh) & 0xfu;
        uint32_t dat  = (pio[dat_idx] >> pin) & 0x1u;
        uint32_t pull = (pio[pull_idx] >> pull_sh) & 0x3u;
        printf("bank=%u pin=%u cfg=0x%x dat=%u pull=%u\n",
               (unsigned)bank, (unsigned)pin, (unsigned)cfg, (unsigned)dat, (unsigned)pull);
    }

    munmap((void *)pio, PAGE_BYTES);
    close(fd);
    return 0;
}
