#include <stddef.h>
#include <stdint.h>
#include "native-attempt.h"

#define RTC_BASE UINT32_C(0x07000000)
#define GP14 (RTC_BASE + UINT32_C(0x100) + 14u * 4u)
#define GP15 (RTC_BASE + UINT32_C(0x100) + 15u * 4u)
#define RETENTION (RTC_BASE + UINT32_C(0x1f8))
#define WDT_CTRL UINT32_C(0x030090b0)
#define WDT_CFG UINT32_C(0x030090b4)
#define WDT_MODE UINT32_C(0x030090b8)
#define STOCK ((const uint8_t *)UINT32_C(0x21000))
#define NATIVE ((const uint8_t *)UINT32_C(0x31000))

extern uint8_t copy_start[], copy_end[], saved_context[];

static uint32_t read32(uint32_t address) { return *(volatile uint32_t *)(uintptr_t)address; }
static void write32(uint32_t address, uint32_t value) { *(volatile uint32_t *)(uintptr_t)address = value; }
static void fence(void *unused) { (void)unused; __asm__ volatile("dsb sy" ::: "memory"); }
static uint32_t rtc_read(void *unused, enum attempt_word word)
{
    (void)unused;
    return read32(word == ATTEMPT_COOKIE ? GP14 : GP15);
}
static void rtc_write(void *unused, enum attempt_word word, uint32_t value)
{
    (void)unused;
    write32(word == ATTEMPT_COOKIE ? GP14 : GP15, value);
}
static struct attempt_io io = {0, rtc_read, rtc_write, fence};

static uint32_t fnv(const uint8_t *data, uint32_t bytes)
{
    uint32_t value = UINT32_C(2166136261);
    for (uint32_t i = 0; i < bytes; i++) value = (value ^ data[i]) * UINT32_C(16777619);
    return value;
}

#if CAPSULE_STATE_PRINTS
/*
 * State reporting only. The port is already configured by the SPL; these
 * writes never change the boot decision. The flag stays off for the host
 * proofs, which emulate the capsule without a mapped UART.
 */
#define UART0_BASE UINT32_C(0x05000000)

static void capsule_putc(char c)
{
    while ((*(volatile uint32_t *)(uintptr_t)(UART0_BASE + 0x14u) & 0x20u) == 0u) {
    }
    *(volatile uint32_t *)(uintptr_t)UART0_BASE = (uint32_t)(uint8_t)c;
}

static void capsule_puts(const char *s)
{
    while (*s != '\0') capsule_putc(*s++);
}

static void capsule_hex(uint32_t value)
{
    static const char digits[] = "0123456789abcdef";
    capsule_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4)
        capsule_putc(digits[(value >> shift) & 0xfu]);
}

static void capsule_report(const char *tag, uint32_t value)
{
    capsule_puts("CAPSULE_");
    capsule_puts(tag);
    capsule_puts("=");
    capsule_hex(value);
    capsule_putc('\n');
}
#else
#define capsule_puts(text) ((void)0)
#define capsule_report(tag, value) ((void)0)
#endif

static int header_valid(void)
{
    const uint8_t *header = (void *)UINT32_C(0x20000);
    const uint8_t magic[] = {'e','G','O','N','.','B','T','0'};
    if (read32(UINT32_C(0x20010)) != UINT32_C(0x20000)) return 0;
    for (uint32_t i = 0; i < sizeof(magic); i++) if (header[i + 4] != magic[i]) return 0;
    return 1;
}

static uint32_t prepare_copy(const uint8_t *source)
{
    volatile uint8_t *stub = (void *)UINT32_C(0x50000);
    volatile uint8_t *context = (void *)UINT32_C(0x52000);
    for (uint32_t i = 0; i < (uint32_t)(copy_end - copy_start); i++) stub[i] = copy_start[i];
    for (uint32_t i = 0; i < 72; i++) context[i] = saved_context[i];
    return (uint32_t)(uintptr_t)source;
}

#if RAW_CAPSULE_ARM_PROTOCOL
static int stop_new_watchdog(void)
{
    write32(WDT_MODE, 0);
    fence(0);
    return !(read32(WDT_MODE) & 1u);
}
static int arm_watchdog(void)
{
    write32(WDT_CFG, 1);
    fence(0);
    if (read32(WDT_CFG) != 1u) return 0;
    write32(WDT_MODE, UINT32_C(0xb1));
    fence(0);
    if ((read32(WDT_MODE) & UINT32_C(0xf1)) != UINT32_C(0xb1)) return 0;
    write32(WDT_CTRL, UINT32_C(0x14af));
    fence(0);
    return read32(WDT_CFG) == 1u &&
           (read32(WDT_MODE) & UINT32_C(0xf1)) == UINT32_C(0xb1);
}
#endif

uint32_t capsule_main(void)
{
    if (!header_valid()) return 0;
    capsule_report("RET", read32(RETENTION));
    capsule_report("GP14", read32(GP14));
    capsule_report("GP15", read32(GP15));
    int resume = !!(read32(RETENTION) & UINT32_C(0x10000));
    capsule_report("RESUME", (uint32_t)resume);
    if (resume) {
        capsule_puts("CAPSULE_PATH=STOCK_RESUME\n");
        return fnv(STOCK, UINT32_C(0x10000)) == STOCK_FNV ? prepare_copy(STOCK) : 0;
    }
    struct attempt_pair pair = pair_read(&io);
    /*
     * A pair left over from an older generation can never be acknowledged:
     * attempt_ack only clears the pair that matches the generation currently
     * running. Such a stale record would latch the device in STOCK_RECOVERY
     * forever, so retire it here. A same-generation pending attempt is left
     * untouched.
     */
    if (pair.cookie != 0u && pair.cookie != CAPSULE_COOKIE) {
        rtc_write(0, ATTEMPT_COOKIE, 0u);
        rtc_write(0, ATTEMPT_MARKER, 0u);
        fence(0);
        pair = pair_read(&io);
    }
    if (boot_plan(pair, 0, CAPSULE_COOKIE) != NATIVE_ATTEMPT) {
        capsule_puts("CAPSULE_PATH=STOCK_PAIR\n");
        return fnv(STOCK, UINT32_C(0x10000)) == STOCK_FNV ? prepare_copy(STOCK) : 0;
    }
    capsule_puts("CAPSULE_PATH=NATIVE\n");
    if (fnv(STOCK, UINT32_C(0x10000)) != STOCK_FNV) return 0;
    if (fnv(NATIVE, UINT32_C(0xc000)) != NATIVE_FNV) return prepare_copy(STOCK);
#if RAW_CAPSULE_ARM_PROTOCOL
    /* Normal empty-pair route only. Never take ownership of an already active watchdog. */
    if (read32(WDT_MODE) & 1u) return prepare_copy(STOCK);
    if (!arm_watchdog()) return stop_new_watchdog() ? prepare_copy(STOCK) : 0;
    if (attempt_commit(&io, CAPSULE_COOKIE) != IO_COMPLETE)
        return stop_new_watchdog() ? prepare_copy(STOCK) : 0;
#endif
    return prepare_copy(NATIVE);
}
