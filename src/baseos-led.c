/* BaseOS LED control utility for Allwinner H700 (AXP2202 / AXP717).
 *
 * Keeps kernel axp2202_battery in ownership of the LEDs while giving userspace
 * independent per-LED control:
 *   - work / lowpwr: resolves the SoC PIO bank/pin dynamically from DTB and
 *     switches PIO CFG between Output (0x1) and IO Disable (0x7). Supports
 *     software blink-slow, blink-fast, and gamma-corrected software PWM
 *     breathe with customizable period_ms via a lightweight background daemon.
 *   - chg: controls AXP2202 (AXP717) REG 0x70 (CHGLED) over I2C (0x34).
 *
 * Usage:
 *   baseos-led work   <on|off|blink-slow|blink-fast|breathe|auto|status> [period_ms]
 *   baseos-led lowpwr <on|off|blink-slow|blink-fast|breathe|auto|status> [period_ms]
 *   baseos-led chg    <on|off|blink-slow|blink-fast|breathe|auto|status>
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#define PIO_BASE          0x0300b000u
#define PAGE_BYTES        4096u
#define BANK_STRIDE       0x24u
#define DT_BAT_BASE       "/proc/device-tree/soc@03000000/twi@0x07081400/pmu/bat-power-supply"
#define PMIC_DRIVER_DIR   "/sys/bus/i2c/drivers/axp20x-i2c"
#define PMIC_ADDR         0x34u
#define AXP717_REG_CHGLED 0x70u
#define PIO_LOCK_PATH     "/run/baseos-led.lock"

#define PWM_PERIOD_US         8000u   /* 125 Hz software PWM */
#define PWM_MIN_PULSE_US      40u     /* avoid sub-timer jitter at trough */
#define DEFAULT_BREATHE_MS    2400u
#define DEFAULT_BLINK_SLOW_MS 1000u
#define DEFAULT_BLINK_FAST_MS 250u

static volatile sig_atomic_t g_stop = 0;

/* 128-entry half-wave raised-cosine with gamma 2.2, scaled to 0..8000 us. */
static const uint16_t k_breathe_lut[128] = {
       0,    0,    0,    0,    0,    0,    0,    0,    0,    1,    1,    1,    2,    3,    3,    5,
       6,    8,   10,   13,   16,   20,   25,   30,   36,   43,   50,   59,   69,   80,   92,  106,
     121,  137,  155,  175,  197,  220,  245,  272,  302,  333,  367,  403,  442,  483,  526,  572,
     621,  673,  727,  784,  844,  906,  972, 1040, 1112, 1186, 1263, 1344, 1427, 1513, 1602, 1694,
    1789, 1886, 1987, 2090, 2195, 2303, 2414, 2527, 2642, 2759, 2879, 3000, 3124, 3249, 3375, 3503,
    3632, 3763, 3894, 4027, 4159, 4293, 4427, 4561, 4694, 4828, 4961, 5094, 5226, 5357, 5486, 5615,
    5742, 5867, 5990, 6111, 6230, 6346, 6460, 6571, 6679, 6784, 6885, 6983, 7077, 7167, 7253, 7335,
    7413, 7487, 7556, 7620, 7680, 7735, 7784, 7829, 7869, 7904, 7933, 7957, 7976, 7989, 7997, 8000,
};

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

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

static void pid_file_path(const char *label, char *out, size_t out_sz)
{
    snprintf(out, out_sz, "/run/baseos-led-%s.pid", label);
}

static int is_baseos_led_pid(pid_t pid)
{
    if (pid <= 1)
        return 0;
    if (kill(pid, 0) != 0)
        return 0;
    char path[64];
    snprintf(path, sizeof(path), "/proc/%ld/cmdline", (long)pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    char buf[128];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    for (ssize_t i = 0; i < n; i++) {
        if (buf[i] == '\0')
            buf[i] = ' ';
    }
    return strstr(buf, "baseos-led") != NULL;
}

static pid_t read_daemon_pid(const char *label)
{
    char path[96];
    pid_file_path(label, path, sizeof(path));
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    char buf[32];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = '\0';
    char *end = NULL;
    long v = strtol(buf, &end, 10);
    if (end == buf || v <= 1)
        return -1;
    return (pid_t)v;
}

static void stop_led_daemon(const char *label)
{
    char path[96];
    pid_file_path(label, path, sizeof(path));
    pid_t pid = read_daemon_pid(label);
    if (pid > 1 && is_baseos_led_pid(pid)) {
        (void)kill(pid, SIGTERM);
        struct timespec ts = { .tv_sec = 0, .tv_nsec = 5000000L }; /* 5 ms */
        for (int i = 0; i < 20; i++) {
            if (kill(pid, 0) != 0)
                break;
            nanosleep(&ts, NULL);
        }
        if (kill(pid, 0) == 0 && is_baseos_led_pid(pid)) {
            (void)kill(pid, SIGKILL);
            nanosleep(&ts, NULL);
        }
    }
    (void)unlink(path);
}

static int write_daemon_pid(const char *label, pid_t pid)
{
    char path[96];
    pid_file_path(label, path, sizeof(path));
    int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    char buf[32];
    int len = snprintf(buf, sizeof(buf), "%ld\n", (long)pid);
    ssize_t wr = write(fd, buf, (size_t)len);
    close(fd);
    return (wr == len) ? 0 : -1;
}

static void ts_add_us(struct timespec *ts, uint64_t add_us)
{
    uint64_t ns = (uint64_t)ts->tv_nsec + add_us * 1000ull;
    ts->tv_sec += (time_t)(ns / 1000000000ull);
    ts->tv_nsec = (long)(ns % 1000000000ull);
}

static uint64_t ts_diff_us(const struct timespec *a, const struct timespec *b)
{
    int64_t ds = (int64_t)a->tv_sec - (int64_t)b->tv_sec;
    int64_t dns = (int64_t)a->tv_nsec - (int64_t)b->tv_nsec;
    int64_t total_ns = ds * 1000000000ll + dns;
    return total_ns > 0 ? (uint64_t)(total_ns / 1000ll) : 0ull;
}

static void sleep_abs_until(const struct timespec *target)
{
    while (!g_stop) {
        int rc = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, target, NULL);
        if (rc == 0 || rc != EINTR)
            break;
    }
}

static void pio_write_led(int lock_fd, volatile uint32_t *pio,
                          uint32_t cfg_idx, uint32_t cfg_sh,
                          uint32_t dat_idx, uint32_t pin,
                          int state /* 0=off, 1=on, 2=auto */)
{
    if (lock_fd >= 0)
        (void)flock(lock_fd, LOCK_EX);

    if (state == 0) {
        uint32_t cfg = pio[cfg_idx];
        pio[cfg_idx] = (cfg & ~(0xfu << cfg_sh)) | (0x7u << cfg_sh); /* IO Disable */
    } else if (state == 1) {
        uint32_t dat = pio[dat_idx];
        pio[dat_idx] = dat | (1u << pin);
        uint32_t cfg = pio[cfg_idx];
        pio[cfg_idx] = (cfg & ~(0xfu << cfg_sh)) | (0x1u << cfg_sh); /* Output */
    } else {
        uint32_t cfg = pio[cfg_idx];
        pio[cfg_idx] = (cfg & ~(0xfu << cfg_sh)) | (0x1u << cfg_sh); /* Output (kernel state) */
    }

    if (lock_fd >= 0)
        (void)flock(lock_fd, LOCK_UN);
}

static void run_gpio_daemon(int mode /* 4=blink, 5=breathe */, uint32_t period_ms,
                            int lock_fd, volatile uint32_t *pio,
                            uint32_t cfg_idx, uint32_t cfg_sh,
                            uint32_t dat_idx, uint32_t pin)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGHUP, SIG_IGN);

    (void)setpriority(PRIO_PROCESS, 0, -10);

    struct timespec start_ts, frame_ts;
    clock_gettime(CLOCK_MONOTONIC, &start_ts);
    frame_ts = start_ts;

    if (mode == 4) {
        /* Blink: 25% on / 75% off (matches AXP2202 hardware blink duty) */
        uint64_t period_us = (uint64_t)period_ms * 1000ull;
        uint64_t on_us = period_us / 4ull;
        if (on_us < 20000ull)
            on_us = 20000ull;
        if (on_us >= period_us)
            on_us = period_us / 2ull;

        while (!g_stop) {
            pio_write_led(lock_fd, pio, cfg_idx, cfg_sh, dat_idx, pin, 1);
            struct timespec off_ts = frame_ts;
            ts_add_us(&off_ts, on_us);
            sleep_abs_until(&off_ts);
            if (g_stop)
                break;

            pio_write_led(lock_fd, pio, cfg_idx, cfg_sh, dat_idx, pin, 0);
            ts_add_us(&frame_ts, period_us);
            sleep_abs_until(&frame_ts);
        }
    } else {
        /* Breathe: 125 Hz software PWM with gamma-corrected cosine curve */
        uint64_t period_us = (uint64_t)period_ms * 1000ull;
        while (!g_stop) {
            uint64_t elapsed_us = ts_diff_us(&frame_ts, &start_ts);
            uint64_t pos_us = elapsed_us % period_us;
            uint32_t step = (uint32_t)((pos_us * 256ull) / period_us);
            if (step > 255u)
                step = 255u;
            uint32_t idx = (step < 128u) ? step : (255u - step);
            uint32_t on_us = k_breathe_lut[idx];

            struct timespec next_ts = frame_ts;
            ts_add_us(&next_ts, PWM_PERIOD_US);

            if (on_us < PWM_MIN_PULSE_US) {
                pio_write_led(lock_fd, pio, cfg_idx, cfg_sh, dat_idx, pin, 0);
                sleep_abs_until(&next_ts);
            } else if (on_us >= PWM_PERIOD_US - PWM_MIN_PULSE_US) {
                pio_write_led(lock_fd, pio, cfg_idx, cfg_sh, dat_idx, pin, 1);
                sleep_abs_until(&next_ts);
            } else {
                pio_write_led(lock_fd, pio, cfg_idx, cfg_sh, dat_idx, pin, 1);
                struct timespec off_ts = frame_ts;
                ts_add_us(&off_ts, on_us);
                sleep_abs_until(&off_ts);
                if (g_stop)
                    break;
                pio_write_led(lock_fd, pio, cfg_idx, cfg_sh, dat_idx, pin, 0);
                sleep_abs_until(&next_ts);
            }

            frame_ts = next_ts;
        }
    }
}

static int parse_period_ms(const char *arg, uint32_t min_ms, uint32_t max_ms, uint32_t *out_ms)
{
    if (!arg || !*arg)
        return -1;
    char *end = NULL;
    unsigned long v = strtoul(arg, &end, 10);
    if (end == arg || *end != '\0' || v < min_ms || v > max_ms)
        return -1;
    *out_ms = (uint32_t)v;
    return 0;
}

static int handle_gpio_led(const char *label, const char *dt_prop,
                           const char *action, const char *period_arg)
{
    int mode = -1; /* 0=off, 1=on, 2=auto, 3=status, 4=blink, 5=breathe */
    uint32_t period_ms = 0;

    if (strcmp(action, "off") == 0) {
        mode = 0;
    } else if (strcmp(action, "on") == 0) {
        mode = 1;
    } else if (strcmp(action, "auto") == 0) {
        mode = 2;
    } else if (strcmp(action, "status") == 0) {
        mode = 3;
    } else if (strcmp(action, "blink-slow") == 0) {
        mode = 4;
        period_ms = DEFAULT_BLINK_SLOW_MS;
    } else if (strcmp(action, "blink-fast") == 0) {
        mode = 4;
        period_ms = DEFAULT_BLINK_FAST_MS;
    } else if (strcmp(action, "breathe") == 0) {
        mode = 5;
        period_ms = DEFAULT_BREATHE_MS;
    } else {
        fprintf(stderr,
                "usage: baseos-led %s <on|off|blink-slow|blink-fast|breathe|auto|status> [period_ms]\n",
                label);
        return 2;
    }

    if (period_arg != NULL) {
        if (mode != 4 && mode != 5) {
            fprintf(stderr, "baseos-led: period_ms is only valid for blink/breathe\n");
            return 2;
        }
        uint32_t min_ms = (mode == 5) ? 300u : 100u;
        if (parse_period_ms(period_arg, min_ms, 20000u, &period_ms) != 0) {
            fprintf(stderr, "baseos-led: period_ms must be %u..20000\n", min_ms);
            return 2;
        }
    }

    uint32_t bank = 0, pin = 0;
    if (resolve_gpio_pin(dt_prop, &bank, &pin) != 0) {
        fprintf(stderr, "baseos-led: %s not found in device tree\n", dt_prop);
        return 1;
    }

    if (mode != 3)
        stop_led_daemon(label);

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

    if (mode == 3) {
        uint32_t cfg  = (pio[cfg_idx] >> cfg_sh) & 0xfu;
        uint32_t dat  = (pio[dat_idx] >> pin) & 0x1u;
        uint32_t pull = (pio[pull_idx] >> pull_sh) & 0x3u;
        pid_t dpid = read_daemon_pid(label);
        if (dpid > 1 && is_baseos_led_pid(dpid)) {
            printf("led=%s bank=%u pin=%u cfg=0x%x dat=%u pull=%u daemon=running(pid=%ld)\n",
                   label, (unsigned)bank, (unsigned)pin, (unsigned)cfg,
                   (unsigned)dat, (unsigned)pull, (long)dpid);
        } else {
            printf("led=%s bank=%u pin=%u cfg=0x%x dat=%u pull=%u daemon=none\n",
                   label, (unsigned)bank, (unsigned)pin, (unsigned)cfg,
                   (unsigned)dat, (unsigned)pull);
        }
        munmap((void *)pio, PAGE_BYTES);
        close(fd);
        return 0;
    }

    int lock_fd = open(PIO_LOCK_PATH, O_CREAT | O_RDWR | O_CLOEXEC, 0644);

    if (mode == 0 || mode == 1 || mode == 2) {
        pio_write_led(lock_fd, pio, cfg_idx, cfg_sh, dat_idx, pin, mode);
        if (lock_fd >= 0)
            close(lock_fd);
        munmap((void *)pio, PAGE_BYTES);
        close(fd);
        return 0;
    }

    /* Fork background daemon for blink / breathe with parent-child sync */
    int sync_pipe[2];
    if (pipe(sync_pipe) != 0) {
        perror("baseos-led: pipe");
        if (lock_fd >= 0)
            close(lock_fd);
        munmap((void *)pio, PAGE_BYTES);
        close(fd);
        return 1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        perror("baseos-led: fork");
        close(sync_pipe[0]);
        close(sync_pipe[1]);
        if (lock_fd >= 0)
            close(lock_fd);
        munmap((void *)pio, PAGE_BYTES);
        close(fd);
        return 1;
    }

    if (pid > 0) {
        /* Parent: record PID file before releasing child so immediate stop cannot race */
        close(sync_pipe[0]);
        (void)write_daemon_pid(label, pid);
        char go = '1';
        (void)write(sync_pipe[1], &go, 1);
        close(sync_pipe[1]);
        if (lock_fd >= 0)
            close(lock_fd);
        munmap((void *)pio, PAGE_BYTES);
        close(fd);
        return 0;
    }

    /* Child daemon */
    close(sync_pipe[1]);
    char go = 0;
    (void)read(sync_pipe[0], &go, 1);
    close(sync_pipe[0]);

    (void)setsid();
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
        (void)dup2(devnull, STDIN_FILENO);
        (void)dup2(devnull, STDOUT_FILENO);
        (void)dup2(devnull, STDERR_FILENO);
        if (devnull > STDERR_FILENO)
            close(devnull);
    }

    run_gpio_daemon(mode, period_ms, lock_fd, pio, cfg_idx, cfg_sh, dat_idx, pin);

    if (lock_fd >= 0)
        close(lock_fd);
    munmap((void *)pio, PAGE_BYTES);
    close(fd);
    _exit(0);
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
            "  baseos-led work   <on|off|blink-slow|blink-fast|breathe|auto|status> [period_ms]\n"
            "  baseos-led lowpwr <on|off|blink-slow|blink-fast|breathe|auto|status> [period_ms]\n"
            "  baseos-led chg    <on|off|blink-slow|blink-fast|breathe|auto|status>\n");
}

int main(int argc, char **argv)
{
    if (argc < 3 || argc > 4) {
        usage();
        return 2;
    }
    const char *period_arg = (argc == 4) ? argv[3] : NULL;
    if (strcmp(argv[1], "work") == 0)
        return handle_gpio_led("work", "work_led", argv[2], period_arg);
    if (strcmp(argv[1], "lowpwr") == 0)
        return handle_gpio_led("lowpwr", "low_pwr_led", argv[2], period_arg);
    if (strcmp(argv[1], "chg") == 0) {
        if (period_arg != NULL) {
            fprintf(stderr, "baseos-led: chg does not support custom period_ms\n");
            return 2;
        }
        return handle_chg_led(argv[2]);
    }

    usage();
    return 2;
}
