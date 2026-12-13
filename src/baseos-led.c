/* BaseOS LED control utility for Allwinner H700 (AXP2202 / AXP717).
 *
 * Keeps kernel axp2202_battery in ownership of the LEDs while giving userspace
 * independent per-LED control:
 *   - work / lowpwr: resolves the SoC PIO bank/pin dynamically from DTB and
 *     switches PIO CFG between Output (0x1) and IO Disable (0x7).
 *   - chg: controls AXP2202 (AXP717) REG 0x70 (CHGLED) over I2C (0x34).
 *
 * Usage:
 *   baseos-led work   <on|off|auto|status>
 *   baseos-led lowpwr <on|off|auto|status>
 *   baseos-led chg    <on|off|blink-slow|blink-fast|breathe|auto|status>
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define PIO_BASE         0x0300b000u
#define PAGE_BYTES       4096u
#define BANK_STRIDE      0x24u
#define DT_BAT_BASE      "/proc/device-tree/soc@03000000/twi@0x07081400/pmu/bat-power-supply"
#define PMIC_DRIVER_DIR  "/sys/bus/i2c/drivers/axp20x-i2c"
#define PMIC_ADDR        0x34u
#define AXP717_REG_CHGLED 0x70u

static uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           (uint32_t)p[3];
}

static int read_dt_u32(const char *prop, uint32_t *out)
{
    char path[256];
    uint8_t buf[4];
    snprintf(path, sizeof(path), "%s/%s", DT_BAT_BASE, prop);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, buf, sizeof(buf));
    close(fd);
    if (n != 4)
        return -1;
    *out = read_be32(buf);
    return 0;
}

static int resolve_gpio_pin(const char *prop, uint32_t *out_bank, uint32_t *out_pin)
{
    char path[256];
    uint8_t buf[28];
    snprintf(path, sizeof(path), "%s/%s", DT_BAT_BASE, prop);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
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

static int handle_gpio_led(const char *label, const char *dt_prop, const char *action)
{
    int mode = -1; /* 0=off, 1=on, 2=auto, 3=status */
    if (strcmp(action, "off") == 0)
        mode = 0;
    else if (strcmp(action, "on") == 0)
        mode = 1;
    else if (strcmp(action, "auto") == 0)
        mode = 2;
    else if (strcmp(action, "status") == 0)
        mode = 3;
    else {
        fprintf(stderr, "usage: baseos-led %s <on|off|auto|status>\n", label);
        return 2;
    }

    uint32_t bank = 0, pin = 0;
    if (resolve_gpio_pin(dt_prop, &bank, &pin) != 0) {
        fprintf(stderr, "baseos-led: %s not found in device tree\n", dt_prop);
        return 1;
    }

    int open_flags = (mode == 3 ? O_RDONLY : O_RDWR) | O_SYNC | O_CLOEXEC;
    int prot = (mode == 3) ? PROT_READ : (PROT_READ | PROT_WRITE);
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
        pio[cfg_idx] = (cfg & ~(0xfu << cfg_sh)) | (0x7u << cfg_sh); /* IO Disable */
    } else if (mode == 1) {
        uint32_t dat = pio[dat_idx];
        pio[dat_idx] = dat | (1u << pin);
        uint32_t cfg = pio[cfg_idx];
        pio[cfg_idx] = (cfg & ~(0xfu << cfg_sh)) | (0x1u << cfg_sh); /* Output */
    } else if (mode == 2) {
        uint32_t cfg = pio[cfg_idx];
        pio[cfg_idx] = (cfg & ~(0xfu << cfg_sh)) | (0x1u << cfg_sh); /* Output (kernel state) */
    } else {
        uint32_t cfg  = (pio[cfg_idx] >> cfg_sh) & 0xfu;
        uint32_t dat  = (pio[dat_idx] >> pin) & 0x1u;
        uint32_t pull = (pio[pull_idx] >> pull_sh) & 0x3u;
        printf("led=%s bank=%u pin=%u cfg=0x%x dat=%u pull=%u\n",
               label, (unsigned)bank, (unsigned)pin, (unsigned)cfg, (unsigned)dat, (unsigned)pull);
    }

    munmap((void *)pio, PAGE_BYTES);
    close(fd);
    return 0;
}

static int find_axp2202_bus(unsigned *out_bus)
{
    DIR *d = opendir(PMIC_DRIVER_DIR);
    if (!d)
        return -1;
    struct dirent *e;
    int found = 0;
    while ((e = readdir(d)) != NULL) {
        unsigned bus = 0, addr = 0;
        char tail = 0;
        if (sscanf(e->d_name, "%u-%x%c", &bus, &addr, &tail) != 2)
            continue;
        if (addr != PMIC_ADDR)
            continue;
        char name_path[512];
        snprintf(name_path, sizeof(name_path), "%s/%s/name", PMIC_DRIVER_DIR, e->d_name);
        int fd = open(name_path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        char part[64];
        ssize_t n = read(fd, part, sizeof(part) - 1);
        close(fd);
        if (n <= 0)
            continue;
        part[n] = '\0';
        part[strcspn(part, " \t\r\n")] = '\0';
        if (strcmp(part, "axp2202") == 0) {
            *out_bus = bus;
            found = 1;
            break;
        }
    }
    closedir(d);
    return found ? 0 : -1;
}

static int i2c_read_reg(int fd, uint8_t reg, uint8_t *val)
{
    struct i2c_msg msgs[2] = {
        { .addr = PMIC_ADDR, .flags = 0,        .len = 1, .buf = &reg },
        { .addr = PMIC_ADDR, .flags = I2C_M_RD, .len = 1, .buf = val  },
    };
    struct i2c_rdwr_ioctl_data data = { .msgs = msgs, .nmsgs = 2 };
    return ioctl(fd, I2C_RDWR, &data) < 0 ? -1 : 0;
}

static int i2c_write_reg(int fd, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    struct i2c_msg msg = { .addr = PMIC_ADDR, .flags = 0, .len = 2, .buf = buf };
    struct i2c_rdwr_ioctl_data data = { .msgs = &msg, .nmsgs = 1 };
    return ioctl(fd, I2C_RDWR, &data) < 0 ? -1 : 0;
}

static const char *describe_chgled(uint8_t v)
{
    uint8_t fn = v & 0x07u;
    if (fn == 0x00u) return "auto-type-a";
    if (fn == 0x01u) return "auto-type-b";
    if (fn == 0x02u) return "auto-breathe";
    if (fn == 0x03u) return (v & 0x40u) ? "breathe" : "breathe-off";
    if (fn == 0x06u) {
        switch ((v >> 4) & 0x03u) {
            case 0: return "off";
            case 1: return "blink-slow";
            case 2: return "blink-fast";
            case 3: return "on";
        }
    }
    return "unknown";
}

static int handle_chg_led(const char *action)
{
    int is_status = (strcmp(action, "status") == 0);
    uint8_t new_val = 0;

    if (!is_status) {
        if (strcmp(action, "off") == 0) {
            new_val = 0x06u; /* REG70[2:0]=110 manual, [5:4]=00 Hi-Z */
        } else if (strcmp(action, "on") == 0) {
            new_val = 0x36u; /* REG70[2:0]=110 manual, [5:4]=11 drive low */
        } else if (strcmp(action, "blink-slow") == 0) {
            new_val = 0x16u; /* REG70[2:0]=110 manual, [5:4]=01 1Hz */
        } else if (strcmp(action, "blink-fast") == 0) {
            new_val = 0x26u; /* REG70[2:0]=110 manual, [5:4]=10 4Hz */
        } else if (strcmp(action, "breathe") == 0) {
            new_val = 0x43u; /* REG70[2:0]=011 breathe by bit 6, [6]=1 */
        } else if (strcmp(action, "auto") == 0) {
            uint32_t dt_type = 0;
            if (read_dt_u32("pmu_chgled_type", &dt_type) == 0 && dt_type <= 2u)
                new_val = (uint8_t)dt_type;
            else
                new_val = 0x00u;
        } else {
            fprintf(stderr, "usage: baseos-led chg <on|off|blink-slow|blink-fast|breathe|auto|status>\n");
            return 2;
        }
    }

    unsigned bus = 0;
    if (find_axp2202_bus(&bus) != 0) {
        fprintf(stderr, "baseos-led: axp2202 PMIC not found on I2C\n");
        return 1;
    }

    char dev[64];
    snprintf(dev, sizeof(dev), "/dev/i2c-%u", bus);
    int fd = open(dev, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        perror("baseos-led: open i2c");
        return 1;
    }
    if (ioctl(fd, I2C_SLAVE_FORCE, PMIC_ADDR) < 0) {
        perror("baseos-led: I2C_SLAVE_FORCE");
        close(fd);
        return 1;
    }

    if (is_status) {
        uint8_t cur = 0;
        if (i2c_read_reg(fd, AXP717_REG_CHGLED, &cur) != 0) {
            perror("baseos-led: i2c read");
            close(fd);
            return 1;
        }
        printf("led=chg bus=%u addr=0x%02x reg70=0x%02x mode=%s\n",
               bus, PMIC_ADDR, (unsigned)cur, describe_chgled(cur));
    } else {
        if (i2c_write_reg(fd, AXP717_REG_CHGLED, new_val) != 0) {
            perror("baseos-led: i2c write");
            close(fd);
            return 1;
        }
    }

    close(fd);
    return 0;
}

static void usage(void)
{
    fprintf(stderr,
            "usage:\n"
            "  baseos-led work   <on|off|auto|status>\n"
            "  baseos-led lowpwr <on|off|auto|status>\n"
            "  baseos-led chg    <on|off|blink-slow|blink-fast|breathe|auto|status>\n");
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        usage();
        return 2;
    }
    if (strcmp(argv[1], "work") == 0)
        return handle_gpio_led("work", "work_led", argv[2]);
    if (strcmp(argv[1], "lowpwr") == 0)
        return handle_gpio_led("lowpwr", "low_pwr_led", argv[2]);
    if (strcmp(argv[1], "chg") == 0)
        return handle_chg_led(argv[2]);

    usage();
    return 2;
}
