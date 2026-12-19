/*
 * BaseOS H700 framebuffer frontend selector / diagnostic control center.
 * The H700 kernel has no fbcon; this UI draws directly to /dev/fb0.
 * It does not launch or modify frontend binaries.
 */
#define _DEFAULT_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include "baseos-control-center-input.h"

#define MAX_INPUTS 24
#define MAX_ENTRIES 64
#define FIELD 320
#define LABEL 160
#define CATALOG "/run/baseos-frontend-catalog"
#define SELECTION "/run/baseos-frontend-selection"
#define MANAGER "/usr/sbin/baseos-frontend-manager"
#define CONFIG_SAVE "/usr/sbin/baseos-config-save"
#define FONT "/usr/share/baseos/boot.ttf"
#define CJK_FONT "/usr/share/baseos/boot-cjk.ttc"
#define TEST_AXIS_LX BASEOS_TEST_AXIS_LX
#define TEST_AXIS_LY BASEOS_TEST_AXIS_LY
#define TEST_AXIS_RX BASEOS_TEST_AXIS_RX
#define TEST_AXIS_RY BASEOS_TEST_AXIS_RY

typedef struct {
    char id[64], label[LABEL], package[64], profile[64];
    char root[FIELD], package_dir[FIELD], profile_config[FIELD];
    char kind[24], status[24];
    int priority;
} Frontend;

typedef struct { int fd; BaseOSInputState state; } Input;

static Frontend entries[MAX_ENTRIES];
static Input inputs[MAX_INPUTS];
static int entry_count, input_count, selected, offset;
static int fb_fd = -1;
static uint8_t *fb_mem;
static uint8_t *fb_canvas;
static size_t fb_size;
static size_t fb_frame_size;
static struct fb_var_screeninfo fb_var;
static struct fb_fix_screeninfo fb_fix;
static FT_Library ft_lib;
static FT_Face ft_face;
static FT_Face ft_cjk_face;
static int confirm_mode;
static int confirm_action;
static int page_diagnostics;
static int diagnostics_selection;
static int ui_chinese = 1;
static int last_tested_key = -1;
static long long last_select_ms;
static char profile_source_id[64];
static int text_entry_mode;
static int text_entry_cursor;
static int text_entry_caps;
static char text_entry[48];
/* RG34XX/H700 vendor button layout: L2/R2 report BTN_SELECT/BTN_START and
 * MENU reports BTN_TL2, so the on-screen names cannot follow the Linux names. */
static int h700_keys = 1;
static char status_text[160] = "Ready";
static char current_default_id[64] = "auto";
static char current_selector_key[64] = "L1,R1";
static volatile sig_atomic_t running = 1;

enum { CONFIRM_NONE, CONFIRM_PROFILE, CONFIRM_PACKAGE };
enum { TEXT_ENTRY_NONE, TEXT_ENTRY_CREATE_PROFILE, TEXT_ENTRY_RENAME_PROFILE,
       TEXT_ENTRY_RENAME_PACKAGE };

static const char *ui_translate(const char *s);
static void set_status(const char *message);
static void load_ui_language(void);
static void toggle_ui_language(void);

static void stop_ui(int sig) { (void)sig; running = 0; }

/* Key state rebuilt from the event stream itself. EVIOCGKEY on the H700
 * nodes has not been dependable, and the button-test exit chord is the only
 * way out of that page, so the UI must not depend on the ioctl alone. */
static unsigned char key_down_bits[KEY_MAX / 8 + 1];

static long long now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void note_key_event(unsigned int code, int value)
{
    if (code > KEY_MAX) return;
    if (value)
        key_down_bits[code / 8] |= (unsigned char)(1u << (code % 8));
    else
        key_down_bits[code / 8] &= (unsigned char)~(1u << (code % 8));
}

static int bit_set(const unsigned long *bits, int n)
{
    return (bits[n / (8 * (int)sizeof(unsigned long))] >>
            (n % (8 * (int)sizeof(unsigned long)))) & 1UL;
}

static int open_inputs(void)
{
    DIR *dir = opendir("/dev/input");
    struct dirent *de;
    if (!dir) return 0;
    input_count = 0;
    while ((de = readdir(dir)) != NULL && input_count < MAX_INPUTS) {
        char path[FIELD];
        unsigned long keybits[(KEY_MAX + 8 * sizeof(unsigned long)) /
                              (8 * sizeof(unsigned long))];
        unsigned long absbits[(ABS_MAX + 8 * sizeof(unsigned long)) /
                              (8 * sizeof(unsigned long))];
        int fd, has_key_input, has_hat_input, has_axis_input;
        if (strncmp(de->d_name, "event", 5) != 0) continue;
        if (snprintf(path, sizeof(path), "/dev/input/%s", de->d_name) >=
            (int)sizeof(path)) continue;
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        memset(keybits, 0, sizeof(keybits));
        memset(absbits, 0, sizeof(absbits));
        has_key_input = ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits) >= 0 &&
            (bit_set(keybits, BTN_SOUTH) || bit_set(keybits, BTN_EAST) ||
             bit_set(keybits, BTN_WEST) || bit_set(keybits, BTN_C) ||
             bit_set(keybits, BTN_Z) || bit_set(keybits, BTN_NORTH) ||
             bit_set(keybits, BTN_START) || bit_set(keybits, BTN_SELECT) ||
             bit_set(keybits, BTN_TL) || bit_set(keybits, BTN_TR) ||
             bit_set(keybits, BTN_TL2) || bit_set(keybits, BTN_TR2) ||
             bit_set(keybits, BTN_THUMBL) || bit_set(keybits, BTN_THUMBR) ||
             bit_set(keybits, BTN_MODE) ||
             bit_set(keybits, KEY_UP) || bit_set(keybits, KEY_DOWN) ||
             bit_set(keybits, KEY_LEFT) || bit_set(keybits, KEY_RIGHT) ||
             bit_set(keybits, BTN_DPAD_UP) || bit_set(keybits, BTN_DPAD_DOWN) ||
             bit_set(keybits, BTN_DPAD_LEFT) || bit_set(keybits, BTN_DPAD_RIGHT) ||
             bit_set(keybits, KEY_VOLUMEUP) || bit_set(keybits, KEY_VOLUMEDOWN));
        has_hat_input = ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits) >= 0 &&
            (bit_set(absbits, ABS_HAT0X) || bit_set(absbits, ABS_HAT0Y));
        has_axis_input = ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits) >= 0 &&
            (bit_set(absbits, ABS_X) || bit_set(absbits, ABS_Y) ||
             bit_set(absbits, ABS_Z) || bit_set(absbits, ABS_RX) ||
             bit_set(absbits, ABS_RY) || bit_set(absbits, ABS_RZ));
        if (!has_key_input && !has_hat_input && !has_axis_input) {
            close(fd);
            continue;
        }
        Input *input = &inputs[input_count++];
        memset(input, 0, sizeof(*input));
        input->fd = fd;
        struct input_absinfo absinfo;
        if (bit_set(absbits, ABS_HAT0X) &&
            ioctl(fd, EVIOCGABS(ABS_HAT0X), &absinfo) == 0)
            input->state.hat_x = absinfo.value;
        if (bit_set(absbits, ABS_HAT0Y) &&
            ioctl(fd, EVIOCGABS(ABS_HAT0Y), &absinfo) == 0)
            input->state.hat_y = absinfo.value;
        if (has_axis_input) {
            /* Anbernic H700 ANBERNIC-keys (ABS=0x3003c) omits ABS_X/ABS_Y and
             * reports Left stick on ABS_Z/ABS_RX and Right stick on ABS_RY/ABS_RZ. */
            int shifted_h700 = !bit_set(absbits, ABS_X) && !bit_set(absbits, ABS_Y) &&
                (bit_set(absbits, ABS_Z) || bit_set(absbits, ABS_RZ));
            int axis_codes[4] = {
                shifted_h700 ? ABS_Z : ABS_X,
                shifted_h700 ? ABS_RX : ABS_Y,
                shifted_h700 ? ABS_RY : ABS_RX,
                shifted_h700 ? ABS_RZ : ABS_RY
            };
            for (int a = 0; a < 4; ++a) {
                if (!bit_set(absbits, axis_codes[a])) continue;
                if (ioctl(fd, EVIOCGABS(axis_codes[a]), &absinfo) == 0)
                    baseos_init_stick_axis(&input->state.axes[a], axis_codes[a],
                                           absinfo.minimum, absinfo.maximum,
                                           absinfo.flat);
                else
                    baseos_init_stick_axis(&input->state.axes[a], axis_codes[a],
                                           -4096, 4096, 0);
            }
        }
    }
    closedir(dir);
    return input_count;
}

static void close_inputs(void)
{
    for (int i = 0; i < input_count; ++i)
        if (inputs[i].fd >= 0) close(inputs[i].fd);
    input_count = 0;
}

static int key_is_down(int key)
{
    if (key >= 0 && key <= KEY_MAX &&
        (key_down_bits[key / 8] & (1u << (key % 8))))
        return 1;
    unsigned long state[(KEY_MAX + 8 * sizeof(unsigned long)) /
                        (8 * sizeof(unsigned long))];
    memset(state, 0, sizeof(state));
    for (int i = 0; i < input_count; ++i) {
        if (ioctl(inputs[i].fd, EVIOCGKEY(sizeof(state)), state) == 0 &&
            bit_set(state, key)) return 1;
    }
    return 0;
}

static int boot_selector_held(void)
{
    DIR *dir = opendir("/dev/input");
    struct dirent *de;
    FILE *diag = fopen("/data/baseos-input-boot.log", "a");
    int held = 0;

    if (diag) {
        fprintf(diag, "\n=== boot input probe ===\n");
        fflush(diag);
    }
    if (!dir) {
        if (diag) { fprintf(diag, "opendir /dev/input failed: %s\n", strerror(errno)); fclose(diag); }
        return 0;
    }

    while ((de = readdir(dir)) != NULL) {
        char path[FIELD], name[256] = "unknown";
        unsigned long keybits[(KEY_MAX + 8 * sizeof(unsigned long)) /
                              (8 * sizeof(unsigned long))];
        unsigned long state[(KEY_MAX + 8 * sizeof(unsigned long)) /
                            (8 * sizeof(unsigned long))];
        int fd, has_west, has_z, down_west = 0, down_z = 0;

        if (strncmp(de->d_name, "event", 5) != 0) continue;
        if (snprintf(path, sizeof(path), "/dev/input/%s", de->d_name) >=
            (int)sizeof(path)) continue;
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            if (diag) fprintf(diag, "%s open failed: %s\n", path, strerror(errno));
            continue;
        }
        memset(keybits, 0, sizeof(keybits));
        memset(state, 0, sizeof(state));
        (void)ioctl(fd, EVIOCGNAME(sizeof(name)), name);
        int caps_ok = ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits) >= 0;
        has_west = caps_ok && bit_set(keybits, BTN_WEST);
        has_z = caps_ok && bit_set(keybits, BTN_Z);
        int state_ok = ioctl(fd, EVIOCGKEY(sizeof(state)), state) >= 0;
        if (state_ok) {
            down_west = bit_set(state, BTN_WEST);
            down_z = bit_set(state, BTN_Z);
        }
        if (diag)
            fprintf(diag, "%s name=%.120s caps=%s L1(BTN_WEST)=%d/%d R1(BTN_Z)=%d/%d\n",
                    de->d_name, name, caps_ok ? "ok" : "error",
                    has_west, down_west, has_z, down_z);
        if ((has_west && down_west) || (has_z && down_z)) held = 1;
        close(fd);
    }
    closedir(dir);
    if (diag) { fprintf(diag, "selector_held=%d\n", held); fclose(diag); }
    return held;
}

static uint32_t pack_channel(uint8_t c, struct fb_bitfield field)
{
    if (!field.length) return 0;
    uint32_t max = field.length >= 31 ? 0x7fffffffU :
                   ((1U << field.length) - 1U);
    return (((uint32_t)c * max + 127U) / 255U) << field.offset;
}

static uint32_t colour(uint8_t r, uint8_t g, uint8_t b)
{
    return pack_channel(r, fb_var.red) |
           pack_channel(g, fb_var.green) |
           pack_channel(b, fb_var.blue) |
           (fb_var.transp.length ? pack_channel(255, fb_var.transp) : 0);
}

static int panel_rot_ccw = 0;
static char header_brand[72] = "BASEOS / H700";
static char diag_subtitle[72] = "BaseOS / H700";
static char diag_device_en[96] = "Anbernic H700 / Allwinner H700";
static char diag_device_zh[96] = "Anbernic H700 / 全志 H700";

static void load_device_identity(void)
{
    FILE *fp = fopen("/etc/baseos-release", "r");
    if (!fp) return;
    char line[256];
    char model[48] = "";
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (strncmp(line, "BASEOS_PANEL_ROTATION_CCW=", 26) == 0) {
            int r = atoi(line + 26);
            if (r == 0 || r == 90 || r == 180 || r == 270) panel_rot_ccw = r;
        } else if (strncmp(line, "BASEOS_MODEL=", 13) == 0) {
            const char *v = line + 13;
            if (*v == '"') v++;
            size_t n = strlen(v);
            if (n > 0 && v[n - 1] == '"') n--;
            if (n >= sizeof(model)) n = sizeof(model) - 1;
            memcpy(model, v, n);
            model[n] = '\0';
        }
    }
    fclose(fp);
    if (model[0]) {
        char upper[48];
        size_t i;
        for (i = 0; model[i] && i + 1 < sizeof(upper); ++i)
            upper[i] = (model[i] >= 'a' && model[i] <= 'z') ? (char)(model[i] - 32) : model[i];
        upper[i] = '\0';
        snprintf(header_brand, sizeof(header_brand), "BASEOS / %s", upper);
        snprintf(diag_subtitle, sizeof(diag_subtitle), "BaseOS / %s", model);
        snprintf(diag_device_en, sizeof(diag_device_en), "Anbernic %s / Allwinner H700", model);
        snprintf(diag_device_zh, sizeof(diag_device_zh), "Anbernic %s / 全志 H700", model);
    }
}

static int fb_lw(void)
{
    return (panel_rot_ccw == 90 || panel_rot_ccw == 270) ? (int)fb_var.yres : (int)fb_var.xres;
}

static int fb_lh(void)
{
    return (panel_rot_ccw == 90 || panel_rot_ccw == 270) ? (int)fb_var.xres : (int)fb_var.yres;
}

static int map_pixel(int lx, int ly, int *px, int *py)
{
    int lw = fb_lw(), lh = fb_lh();
    if (lx < 0 || ly < 0 || lx >= lw || ly >= lh) return 0;
    switch (panel_rot_ccw) {
        case 90:  *px = ly;          *py = lw - 1 - lx; break;
        case 180: *px = lw - 1 - lx; *py = lh - 1 - ly; break;
        case 270: *px = lh - 1 - ly; *py = lx;          break;
        default:  *px = lx;          *py = ly;          break;
    }
    return (*px >= 0 && *py >= 0 && *px < (int)fb_var.xres && *py < (int)fb_var.yres);
}

static void put_pixel(int x, int y, uint32_t p)
{
    int px, py;
    if (!fb_mem || !map_pixel(x, y, &px, &py)) return;
    unsigned bytes = fb_var.bits_per_pixel / 8;
    if (bytes < 2 || bytes > 4) return;
    uint8_t *dst = fb_canvas + (size_t)py * fb_fix.line_length + (size_t)px * bytes;
    if (bytes == 2) *(uint16_t *)dst = (uint16_t)p;
    else if (bytes == 3) { dst[0] = p; dst[1] = p >> 8; dst[2] = p >> 16; }
    else *(uint32_t *)dst = p;
}

static void fill_rect(int x, int y, int w, int h, uint32_t p)
{
    int lw = fb_lw(), lh = fb_lh();
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > lw) w = lw - x;
    if (y + h > lh) h = lh - y;
    for (int yy = y; yy < y + h; ++yy)
        for (int xx = x; xx < x + w; ++xx) put_pixel(xx, yy, p);
}

static unsigned int utf8_next(const unsigned char **cursor)
{
    const unsigned char *p = *cursor;
    unsigned int cp;
    if (p[0] < 0x80) {
        *cursor = p + 1;
        return p[0];
    }
    if (p[1] != 0 && (p[0] & 0xe0) == 0xc0 && (p[1] & 0xc0) == 0x80) {
        cp = ((unsigned int)(p[0] & 0x1f) << 6) | (p[1] & 0x3f);
        *cursor = p + 2;
        return cp;
    }
    if (p[1] != 0 && p[2] != 0 && (p[0] & 0xf0) == 0xe0 &&
        (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80) {
        cp = ((unsigned int)(p[0] & 0x0f) << 12) |
             ((unsigned int)(p[1] & 0x3f) << 6) | (p[2] & 0x3f);
        *cursor = p + 3;
        return cp;
    }
    if (p[1] != 0 && p[2] != 0 && p[3] != 0 &&
        (p[0] & 0xf8) == 0xf0 && (p[1] & 0xc0) == 0x80 &&
        (p[2] & 0xc0) == 0x80 && (p[3] & 0xc0) == 0x80) {
        cp = ((unsigned int)(p[0] & 0x07) << 18) |
             ((unsigned int)(p[1] & 0x3f) << 12) |
             ((unsigned int)(p[2] & 0x3f) << 6) | (p[3] & 0x3f);
        *cursor = p + 4;
        return cp;
    }
    *cursor = p + 1;
    return '?';
}

static FT_Face face_for_codepoint(unsigned int cp)
{
    if (cp > 0x7f && ft_cjk_face) return ft_cjk_face;
    return ft_face;
}

static void draw_text(int x, int baseline, const char *s, int px, uint32_t fg)
{
    if (!ft_face || !s) return;
    s = ui_translate(s);
    int pen = x;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned int cp = utf8_next(&p);
        FT_Face face = face_for_codepoint(cp);
        if (FT_Set_Pixel_Sizes(face, 0, (FT_UInt)px) != 0 ||
            FT_Load_Char(face, cp, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL)) {
            if (face != ft_face &&
                (FT_Set_Pixel_Sizes(ft_face, 0, (FT_UInt)px) != 0 ||
                 FT_Load_Char(ft_face, '?', FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL)))
                continue;
            if (face == ft_face) continue;
            face = ft_face;
        }
        FT_GlyphSlot glyph = face->glyph;
        FT_Bitmap *bm = &glyph->bitmap;
        int gx = pen + glyph->bitmap_left;
        int gy = baseline - glyph->bitmap_top;
        for (unsigned row = 0; row < bm->rows; ++row) {
            for (unsigned col = 0; col < bm->width; ++col) {
                unsigned alpha = bm->buffer[(size_t)row * (size_t)abs(bm->pitch) + col];
                if (!alpha) continue;
                int xx = gx + (int)col, yy = gy + (int)row;
                int px_x, px_y;
                if (!map_pixel(xx, yy, &px_x, &px_y)) continue;
                uint8_t *src = fb_canvas + (size_t)px_y * fb_fix.line_length +
                               (size_t)px_x * (fb_var.bits_per_pixel / 8);
                uint32_t under = 0;
                unsigned bytes = fb_var.bits_per_pixel / 8;
                if (bytes == 2) under = *(uint16_t *)src;
                else if (bytes == 3) under = src[0] | ((uint32_t)src[1] << 8) |
                                                ((uint32_t)src[2] << 16);
                else if (bytes == 4) under = *(uint32_t *)src;
                uint8_t ur = fb_var.red.length ?
                    (((under >> fb_var.red.offset) & ((1U << fb_var.red.length)-1U)) * 255U /
                     ((1U << fb_var.red.length)-1U)) : 0;
                uint8_t ug = fb_var.green.length ?
                    (((under >> fb_var.green.offset) & ((1U << fb_var.green.length)-1U)) * 255U /
                     ((1U << fb_var.green.length)-1U)) : 0;
                uint8_t ub = fb_var.blue.length ?
                    (((under >> fb_var.blue.offset) & ((1U << fb_var.blue.length)-1U)) * 255U /
                     ((1U << fb_var.blue.length)-1U)) : 0;
                uint8_t fr = fb_var.red.length ?
                    (((fg >> fb_var.red.offset) & ((1U << fb_var.red.length)-1U)) * 255U /
                     ((1U << fb_var.red.length)-1U)) : 0;
                uint8_t fgreen = fb_var.green.length ?
                    (((fg >> fb_var.green.offset) & ((1U << fb_var.green.length)-1U)) * 255U /
                     ((1U << fb_var.green.length)-1U)) : 0;
                uint8_t fb = fb_var.blue.length ?
                    (((fg >> fb_var.blue.offset) & ((1U << fb_var.blue.length)-1U)) * 255U /
                     ((1U << fb_var.blue.length)-1U)) : 0;
                unsigned a = alpha;
                uint8_t nr = (fr * a + ur * (255U - a)) / 255U;
                uint8_t ng = (fgreen * a + ug * (255U - a)) / 255U;
                uint8_t nb = (fb * a + ub * (255U - a)) / 255U;
                put_pixel(xx, yy, colour(nr, ng, nb));
            }
        }
        pen += (int)(glyph->advance.x >> 6);
    }
}

/* Advance width of a string in the loaded face. Only printable ASCII has
 * glyphs in boot.ttf, so anything else is skipped here exactly as draw_text
 * skips it while drawing; measuring and drawing must agree or a name is cut
 * at the wrong place. */
static int text_width(const char *s, int px)
{
    int width = 0;
    if (!ft_face || !s) return 0;
    s = ui_translate(s);
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned int cp = utf8_next(&p);
        FT_Face face = face_for_codepoint(cp);
        if (FT_Set_Pixel_Sizes(face, 0, (FT_UInt)px) != 0 ||
            FT_Load_Char(face, cp, FT_LOAD_DEFAULT)) {
            if (face != ft_face &&
                FT_Set_Pixel_Sizes(ft_face, 0, (FT_UInt)px) == 0 &&
                FT_Load_Char(ft_face, '?', FT_LOAD_DEFAULT) == 0)
                width += (int)(ft_face->glyph->advance.x >> 6);
        } else {
            width += (int)(face->glyph->advance.x >> 6);
        }
    }
    return width;
}

/* Draw one line clipped to max_width. A clipped line ends in "..." so a long
 * profile or package id reads as truncated instead of as a different name. */
static void draw_line(int x, int baseline, const char *s, int px,
                      uint32_t fg, int max_width)
{
    char tmp[220];
    s = ui_translate(s);
    size_t len = strlen(s);
    if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
    memcpy(tmp, s, len);
    tmp[len] = 0;
    if (ft_face && text_width(tmp, px) > max_width) {
        int ell = text_width("...", px);
        while (len > 0) {
            --len;
            while (len > 0 && ((unsigned char)tmp[len] & 0xc0) == 0x80)
                --len;
            tmp[len] = 0;
            if (text_width(tmp, px) + ell <= max_width) break;
        }
        if (len + 3 < sizeof(tmp)) memcpy(tmp + len, "...", 4);
    }
    draw_text(x, baseline, tmp, px, fg);
}

static void read_field(char **fields, int n, int index, char *dst, size_t cap)
{
    if (index >= n || !fields[index]) { dst[0] = 0; return; }
    snprintf(dst, cap, "%s", fields[index]);
}

static void load_current_default(void)
{
    FILE *fp = fopen("/run/baseos.conf", "r");
    char line[256];
    snprintf(current_default_id, sizeof(current_default_id), "auto");
    snprintf(current_selector_key, sizeof(current_selector_key), "L1,R1");
    if (!fp) return;
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, "frontend_id=", 12) == 0) {
            char *value = line + 12;
            value[strcspn(value, "\r\n")] = 0;
            if (*value && strlen(value) < sizeof(current_default_id))
                snprintf(current_default_id, sizeof(current_default_id), "%s", value);
        } else if (strncmp(line, "selector_key=", 13) == 0) {
            char *value = line + 13;
            value[strcspn(value, "\r\n")] = 0;
            if (*value && strlen(value) < sizeof(current_selector_key))
                snprintf(current_selector_key, sizeof(current_selector_key), "%s", value);
        }
    }
    fclose(fp);
}

static int entry_is_default(const Frontend *entry)
{
    return strcmp(current_default_id, "auto") != 0 &&
           strcmp(current_default_id, entry->id) == 0;
}

static int find_entry_by_id(const char *id)
{
    if (!id || !*id) return -1;
    for (int i = 0; i < entry_count; ++i)
        if (strcmp(entries[i].id, id) == 0) return i;
    return -1;
}

static int selector_item_count(void)
{
    /* create, diagnostics, language, boot hotkey. Renaming a profile and
     * renaming the whole frontend folder are key shortcuts on the frontend
     * rows, so they no longer occupy rows of their own. */
    return entry_count + 4;
}

static int source_entry_index(void)
{
    return find_entry_by_id(profile_source_id);
}

static int source_supports_profiles(void)
{
    int i = source_entry_index();
    return i >= 0 &&
           (strcmp(entries[i].kind, "managed") == 0 ||
            strcmp(entries[i].kind, "compat") == 0);
}

static int load_catalog(void)
{
    char prior_selected[64] = "";
    int old_entry_count = entry_count;
    int prior_action = -1;
    if (selected >= 0 && selected < old_entry_count)
        snprintf(prior_selected, sizeof(prior_selected), "%s", entries[selected].id);
    else if (old_entry_count > 0 && selected >= old_entry_count)
        prior_action = selected - old_entry_count;

    load_current_default();
    FILE *fp = fopen(CATALOG, "r");
    char line[1800];
    entry_count = 0;
    if (fp) {
        while (entry_count < MAX_ENTRIES && fgets(line, sizeof(line), fp)) {
            char *fields[10] = {0}, *save = NULL, *p;
            int n = 0;
            line[strcspn(line, "\r\n")] = 0;
            p = strtok_r(line, "|", &save);
            while (p && n < 10) { fields[n++] = p; p = strtok_r(NULL, "|", &save); }
            if (n != 10) continue;
            Frontend *e = &entries[entry_count];
            read_field(fields,n,0,e->id,sizeof(e->id));
            read_field(fields,n,1,e->label,sizeof(e->label));
            read_field(fields,n,2,e->package,sizeof(e->package));
            read_field(fields,n,3,e->profile,sizeof(e->profile));
            read_field(fields,n,4,e->root,sizeof(e->root));
            read_field(fields,n,5,e->package_dir,sizeof(e->package_dir));
            read_field(fields,n,6,e->profile_config,sizeof(e->profile_config));
            read_field(fields,n,8,e->kind,sizeof(e->kind));
            read_field(fields,n,9,e->status,sizeof(e->status));
            e->priority = atoi(fields[7]);
            if (!e->id[0] || !e->label[0]) continue;
            ++entry_count;
        }
        fclose(fp);
    }

    /* Stable partition: enabled entries remain in discovery order, followed
     * by disabled entries. Disabled frontends remain manageable but cannot
     * crowd active choices at the top of the selector. */
    Frontend ordered[MAX_ENTRIES];
    int out = 0;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < entry_count; ++i) {
            int disabled = strcmp(entries[i].status, "disabled") == 0;
            if (disabled == pass) ordered[out++] = entries[i];
        }
    }
    if (out == entry_count)
        memcpy(entries, ordered, (size_t)entry_count * sizeof(entries[0]));

    int old_selected_index = find_entry_by_id(prior_selected);
    if (old_selected_index >= 0) selected = old_selected_index;
    else if (prior_action >= 0) selected = entry_count + prior_action;
    else if (selected < 0) selected = 0;
    if (entry_count == 0) selected = 1; /* open diagnostics when no frontend exists */
    if (selected >= selector_item_count()) selected = selector_item_count() - 1;
    if (selected < 0) selected = 0;

    if (!profile_source_id[0] && entry_count > 0)
        snprintf(profile_source_id, sizeof(profile_source_id), "%s", entries[0].id);
    if (source_entry_index() < 0 && entry_count > 0)
        snprintf(profile_source_id, sizeof(profile_source_id), "%s", entries[0].id);
    return entry_count;
}

static int run_manager(const char *action, const char *id)
{
    pid_t pid = fork();
    int status = 0;
    if (pid < 0) return -1;
    if (pid == 0) {
        if (id) execl(MANAGER, "baseos-frontend-manager", action, id, (char *)NULL);
        else execl(MANAGER, "baseos-frontend-manager", action, (char *)NULL);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static int run_manager_args(const char *action, const char *arg1,
                              const char *arg2, const char *arg3)
{
    pid_t pid = fork();
    int status = 0;
    if (pid < 0) return -1;
    if (pid == 0) {
        if (arg3)
            execl(MANAGER, "baseos-frontend-manager", action, arg1, arg2, arg3,
                  (char *)NULL);
        else if (arg2)
            execl(MANAGER, "baseos-frontend-manager", action, arg1, arg2,
                  (char *)NULL);
        else if (arg1)
            execl(MANAGER, "baseos-frontend-manager", action, arg1, (char *)NULL);
        else
            execl(MANAGER, "baseos-frontend-manager", action, (char *)NULL);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static const char *const selector_key_presets[] = {
    "L1,R1", "L1", "R1", "L2", "R2", "SELECT", "START",
    "A", "B", "X", "Y", "UP", "DOWN", "LEFT", "RIGHT",
    "VOL_UP", "VOL_DOWN"
};

static void format_selector_key_display(const char *raw, char *out, size_t cap)
{
    char copy[64];
    char *save = NULL, *tok;
    size_t used = 0;
    if (!out || cap == 0) return;
    out[0] = 0;
    snprintf(copy, sizeof(copy), "%s", (raw && *raw) ? raw : "L1,R1");
    tok = strtok_r(copy, ",", &save);
    while (tok) {
        const char *label = tok;
        if (strcmp(tok, "VOL_UP") == 0) label = "Vol+";
        else if (strcmp(tok, "VOL_DOWN") == 0) label = "Vol-";
        int n = snprintf(out + used, cap - used, "%s%s", used ? " / " : "", label);
        if (n < 0 || (size_t)n >= cap - used) break;
        used += (size_t)n;
        tok = strtok_r(NULL, ",", &save);
    }
    if (!out[0]) snprintf(out, cap, "L1 / R1");
}

static int save_selector_key(const char *value)
{
    pid_t pid = fork();
    int status = 0;
    if (pid < 0) {
        set_status("Could not save boot hotkey");
        return -1;
    }
    if (pid == 0) {
        execl(CONFIG_SAVE, "baseos-config-save", "selector_key", value, (char *)NULL);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            set_status("Could not save boot hotkey");
            return -1;
        }
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        snprintf(current_selector_key, sizeof(current_selector_key), "%s", value);
        set_status("Boot hotkey saved");
        return 0;
    }
    set_status("Could not save boot hotkey");
    return -1;
}

static void cycle_selector_key(int direction)
{
    int count = (int)(sizeof(selector_key_presets) / sizeof(selector_key_presets[0]));
    int idx = 0;
    for (int i = 0; i < count; ++i) {
        if (strcmp(current_selector_key, selector_key_presets[i]) == 0) {
            idx = i;
            break;
        }
    }
    idx = (idx + direction) % count;
    if (idx < 0) idx += count;
    (void)save_selector_key(selector_key_presets[idx]);
}

static int read_config_value(const char *path, const char *key,
                             char *value, size_t capacity)
{
    FILE *fp = fopen(path, "r");
    if (!fp) return -1;
    char line[256];
    size_t key_len = strlen(key);
    int found = 0;
    value[0] = 0;
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, key, key_len) != 0 || line[key_len] != '=') continue;
        char *p = line + key_len + 1;
        p[strcspn(p, "\r\n")] = 0;
        snprintf(value, capacity, "%s", p);
        found = 1;
    }
    fclose(fp);
    return found ? 0 : -1;
}

static int write_selection(const char *id)
{
    int fd = open(SELECTION, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    size_t n = strlen(id);
    int ok = write(fd, id, n) == (ssize_t)n && write(fd, "\n", 1) == 1;
    fsync(fd);
    close(fd);
    return ok ? 0 : -1;
}

static void reload_catalog(void)
{
    run_manager("catalog", NULL);
    load_catalog();
}


typedef struct { const char *en; const char *zh; } UiTranslation;

static const UiTranslation ui_translations[] = {
    {"Frontend selector", "前端选择"},
    {"Installed frontend profiles", "已安装的前端配置"},
    {"Create profile...", "新建配置..."},
    {"Rename selected profile...", "重命名所选配置..."},
    {"BaseOS diagnostics", "BaseOS 系统诊断"},
    {"Create another independent configuration from the selected profile", "基于所选配置新建独立配置"},
    {"Select a managed or compatible profile first", "请先选择受管理或兼容前端配置"},
    {"Change the selected profile's display name", "修改所选配置的显示名称"},
    {"System, storage, battery and physical button tests", "系统、存储、电池和实体按键测试"},
    {"[DISABLED]", "[已禁用]"},
    {"[DEFAULT]", "[默认]"},
    {"[MANAGED]", "[受管理]"},
    {"[COMPAT]", "[兼容]"},
    {"[LEGACY]", "[旧式]"},
    {"No compatible frontend found. Copy one into Frontends/.", "未发现兼容前端，请将前端放入 Frontends/。"},
    {"A Launch  START Default  SELECT On/off  L1 Profile  Y Profile name  R1 Frontend  X Delete", "A 启动  START 默认  SELECT 启停  L1 删配置  Y 改配置名  R1 改前端名  X 删前端"},
    {"Confirm removal", "确认删除"},
    {"This cannot be undone", "此操作无法撤销"},
    {"Remove this configuration profile?", "确定删除此配置？"},
    {"Delete this frontend package?", "确定删除此前端程序？"},
    {"The shared program and other profiles will remain.", "共享程序和其他配置将保留。"},
    {"All profiles and this program folder will be removed.", "所有配置及此前端程序目录都会删除。"},
    {"Games, Saves and private instance data are preserved.", "Games、Saves 和各配置的独立数据会保留。"},
    {"A Confirm   B Cancel", "A 确认  B 取消"},
    {"System diagnostics", "系统诊断"},
    {"BaseOS / RG34XX", "BaseOS / RG34XX"},
    {"Device", "设备"},
    {"Anbernic RG34XX / Allwinner H700", "Anbernic RG34XX / 全志 H700"},
    {"Kernel", "内核"},
    {"Frontend catalog", "前端列表"},
    {"Storage", "存储"},
    {"/mnt/sdcard mounted", "/mnt/sdcard 已挂载"},
    {"No user-data card mounted", "未挂载用户数据卡"},
    {"Battery", "电量"},
    {"USB Mass Storage", "USB 大容量存储"},
    {"Hold MENU while powering on", "开机时按住 MENU"},
    {"Boot log", "启动日志"},
    {"BUTTON TEST", "按键测试"},
    {"Press A to test every button, trigger and analog stick", "按 A 测试所有按键、扳机和摇杆"},
    {"Button test", "按键测试"},
    {"Handheld control map", "掌机按键布局"},
    {"Press each control; the matching key lights up.", "按下实体按键，对应位置会高亮显示。"},
    {"Waiting for input", "等待输入"},
    {"Other input", "其他输入"},
    {"L3 / Left stick click", "L3 / 左摇杆按下"},
    {"R3 / Right stick click", "R3 / 右摇杆按下"},
    {"Left stick X axis", "左摇杆 X 轴"},
    {"Left stick Y axis", "左摇杆 Y 轴"},
    {"Right stick X axis", "右摇杆 X 轴"},
    {"Right stick Y axis", "右摇杆 Y 轴"},
    {"D-pad Up", "十字键 上"},
    {"D-pad Down", "十字键 下"},
    {"D-pad Left", "十字键 左"},
    {"D-pad Right", "十字键 右"},
    {"X / West", "X / 左侧"},
    {"L1 / Select", "L1 / 选择"},
    {"R1 / Start", "R1 / 开始"},
    {"L2 / Menu", "L2 / 菜单"},
    {"Left stick X axis", "左摇杆 X 轴"},
    {"Left stick Y axis", "左摇杆 Y 轴"},
    {"Right stick X axis", "右摇杆 X 轴"},
    {"Right stick Y axis", "右摇杆 Y 轴"},
    {"Exit: hold SELECT + START (press one, then the other)", "退出：按住 SELECT + START（先按一个再按另一个也可以）"},
    {"Create frontend profile", "新建前端配置"},
    {"Rename frontend profile", "重命名前端配置"},
    {"On-device keyboard", "设备键盘"},
    {"Profile name", "配置名称"},
    {"D-pad Move   A Select   B Backspace   START Save   MENU Exit", "十字键移动  A 输入  B 退格  START 保存  MENU 退出"},
    {"Press buttons and move sticks; hold SELECT then START to exit", "按键或移动摇杆；退出请按住 SELECT 再按 START"},
    {"A Open button test   B Frontend selector   START Refresh", "A 打开按键测试  B 返回前端选择  START 刷新"},
    {"A Open/Launch", "A 打开/启动"},
    {"Cancelled", "已取消"},
    {"Profile removed successfully", "配置已删除"},
    {"Frontend removed successfully", "前端已删除"},
    {"Removal failed; manager rejected the operation", "删除失败：管理器拒绝了操作"},
    {"Unable to write one-boot selection", "无法写入本次启动选择"},
    {"Enable this frontend before launching", "请先启用此前端再启动"},
    {"Diagnostics", "系统诊断"},
    {"Default saved", "默认配置已保存"},
    {"Could not save default profile", "无法保存默认配置"},
    {"Frontend status updated", "前端状态已更新"},
    {"Could not change frontend status", "无法更改前端状态"},
    {"Profile name cannot be empty", "配置名称不能为空"},
    {"Could not generate a unique profile ID", "无法生成唯一的配置 ID"},
    {"Profile creation failed; check the profile name", "创建配置失败，请检查名称"},
    {"Profile created", "配置已创建"},
    {"Profile rename failed; check the profile name", "重命名失败，请检查名称"},
    {"Profile renamed", "配置已重命名"},
    {"Selected profile is no longer available", "所选配置已不可用"},
    {"Enter a name for the new profile", "请输入新配置名称"},
    {"Enter the new profile name", "请输入新的配置名称"},
    {"Rebooting into USB storage mode...", "正在重启并进入 USB 存储模式..."},
    {"Could not request USB storage mode", "无法请求 USB 存储模式"},
    {"USB storage request saved; rebooting", "USB 存储请求已保存，正在重启"},
    {"Language changed to Chinese", "显示语言已切换为中文"},
    {"Language changed to English", "显示语言已切换为英文"},
    {"L1 English", "L1 English"},
    {"L1 中文", "L1 中文"},
    {"USB STORAGE MODE", "USB 存储模式"},
    {"L3 / LEFT STICK", "L3 / 左摇杆"},
    {"R3 / RIGHT STICK", "R3 / 右摇杆"},
    {"CAP", "大写"},
    {"SPACE", "空格"},
    {"BKSP", "退格"},
    {"CLEAR", "清空"},
    {"DONE", "完成"},
    {"CANCEL", "取消"},
    {"Boot selector hotkey", "启动快捷键设置"},
    {"Boot hotkey saved", "启动快捷键已保存"},
    {"Could not save boot hotkey", "无法保存启动快捷键"},
    {"Press any button to bind (MENU to cancel)", "请按下任意按键绑定（按 MENU 取消）"},
    {"Unsupported key; press a GPIO button or MENU to cancel", "不支持此按键，请按实体 GPIO 按键或按 MENU 取消"}
};

static const char *ui_translate(const char *s)
{
    if (!s || !ui_chinese) return s;
    for (size_t i = 0; i < sizeof(ui_translations) / sizeof(ui_translations[0]); ++i)
        if (strcmp(s, ui_translations[i].en) == 0)
            return ui_translations[i].zh;
    return s;
}

static void load_ui_language(void)
{
    FILE *fp = fopen("/data/baseos-ui-language", "r");
    char value[16] = "";
    ui_chinese = 1;
    if (!fp) return;
    if (fgets(value, sizeof(value), fp) && strncmp(value, "en", 2) == 0)
        ui_chinese = 0;
    fclose(fp);
}

static void toggle_ui_language(void)
{
    const char *value;
    FILE *fp;
    ui_chinese = !ui_chinese;
    value = ui_chinese ? "zh\n" : "en\n";
    fp = fopen("/data/baseos-ui-language.tmp", "w");
    if (fp) {
        fputs(value, fp);
        if (fclose(fp) == 0)
            (void)rename("/data/baseos-ui-language.tmp", "/data/baseos-ui-language");
        else
            (void)unlink("/data/baseos-ui-language.tmp");
    }
    set_status(ui_chinese ? "Language changed to Chinese" : "Language changed to English");
}

static void request_usb_storage_mode(void)
{
    FILE *fp = fopen("/data/usb-storage-next-boot", "w");
    if (!fp) {
        set_status("Could not request USB storage mode");
        return;
    }
    fputs("1\n", fp);
    if (fclose(fp) != 0) {
        (void)unlink("/data/usb-storage-next-boot");
        set_status("Could not request USB storage mode");
        return;
    }
    sync();
    set_status("USB storage request saved; rebooting");
    (void)system("/usr/sbin/reboot");
}

static void set_status(const char *message)
{
    snprintf(status_text, sizeof(status_text), "%s", message ? message : "");
}


static int framebuffer_open(void)
{
    fb_fd = open("/dev/fb0", O_RDWR);
    if (fb_fd < 0) return -1;
    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &fb_var) < 0 ||
        ioctl(fb_fd, FBIOGET_FSCREENINFO, &fb_fix) < 0) return -1;
    if (fb_var.bits_per_pixel != 16 && fb_var.bits_per_pixel != 24 &&
        fb_var.bits_per_pixel != 32) return -1;
    fb_size = fb_fix.smem_len;
    if (!fb_size) fb_size = (size_t)fb_fix.line_length * fb_var.yres_virtual;
    fb_frame_size = (size_t)fb_fix.line_length * fb_var.yres;
    if (!fb_frame_size || fb_frame_size > fb_size) return -1;
    fb_mem = mmap(NULL, fb_size, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
    if (fb_mem == MAP_FAILED) { fb_mem = NULL; return -1; }
    fb_canvas = calloc(1, fb_frame_size);
    if (!fb_canvas) return -1;
    if (FT_Init_FreeType(&ft_lib) != 0) return -1;
    if (FT_New_Face(ft_lib, FONT, 0, &ft_face) != 0) return -1;
    /* Chinese defaults to on; keep the Latin face for the existing visual style
     * and use WenQuanYi only for non-ASCII glyphs. The font is optional at runtime
     * so an older system still opens the selector in English-compatible mode. */
    (void)FT_New_Face(ft_lib, CJK_FONT, 0, &ft_cjk_face);
    load_device_identity();
    return 0;
}

static void draw_header(const char *title, const char *subtitle)
{
    int w = fb_lw(), h = fb_lh();
    fill_rect(0, 0, w, h, colour(9, 15, 24));
    fill_rect(0, 0, w, 70, colour(18, 35, 52));
    fill_rect(0, 69, w, 2, colour(41, 190, 165));
    draw_text(28, 37, header_brand, 24, colour(78, 220, 193));
    draw_text(28, 61, title, 21, colour(245, 248, 252));
    if (page_diagnostics == 1)
        draw_text(w - 148, 62, ui_chinese ? "L1 English" : "L1 中文", 13,
                  colour(173,190,205));
    /* Right-aligned status line. It used to start at a fixed x with a fixed
     * width, which clipped long package ids mid-glyph; measure first so the
     * text sits against the margin and ends in "..." when it cannot fit. */
    int sub_max = w - 380;
    if (sub_max < 200) sub_max = 200;
    int sub_w = text_width(subtitle, 15);
    int sub_x = w - 28 - (sub_w < sub_max ? sub_w : sub_max);
    draw_line(sub_x, 43, subtitle, 15, colour(173, 190, 205), sub_max);
}

static void draw_footer(const char *text)
{
    int h = fb_lh(), w = fb_lw();
    fill_rect(0, h - 58, w, 58, colour(18, 35, 52));
    draw_line(24, h - 36, status_text, 14, colour(123, 192, 180), w - 48);
    draw_line(24, h - 13, text, 14, colour(203, 215, 224), w - 48);
}

static void draw_badge(int right_x, int y, const char *text, int px,
                       uint32_t bg, uint32_t fg)
{
    int tw = text_width(text, px);
    int bw = tw + 16, bh = px + 9;
    int x = right_x - bw;
    fill_rect(x, y, bw, bh, bg);
    draw_text(x + 8, y + bh - 7, text, px, fg);
}

static void render_selector(void)
{
    int w = fb_lw();
    int row_h = 48;
    int total = selector_item_count();
    /* The default is shown on the row it belongs to, not in the header: a
     * title far from the list reads like a status of the whole page. */
    draw_header("Frontend selector", "");
    draw_text(28, 106, "Installed frontend profiles", 17, colour(157, 177, 194));
    char count[80];
    snprintf(count, sizeof(count), ui_chinese ? "%d 个配置" : "%d profile(s)", entry_count);
    int count_w = text_width(count, 14);
    draw_text(w - 30 - count_w, 106, count, 14, colour(157, 177, 194));

    int visible = (fb_lh() - 148) / row_h;
    if (visible < 2) visible = 2;
    if (visible > 6) visible = 6;
    if (selected < offset) offset = selected;
    if (selected >= offset + visible) offset = selected - visible + 1;
    if (offset > total - visible) offset = total - visible;
    if (offset < 0) offset = 0;

    for (int i = 0; i < visible && offset + i < total; ++i) {
        int index = offset + i, y = 114 + i * row_h;
        int is_selected = index == selected;
        fill_rect(20, y, w - 40, 44,
                  is_selected ? colour(31, 69, 78) : colour(17, 27, 39));
        if (is_selected) fill_rect(20, y, 5, 44, colour(63, 220, 183));
        if (index < entry_count) {
            Frontend *e = &entries[index];
            int disabled = strcmp(e->status, "disabled") == 0;
            const char *kind = strcmp(e->kind, "managed") == 0 ?
                               (ui_chinese ? "BaseOS 托管" : "BaseOS managed") :
                               strcmp(e->kind, "compat") == 0 ?
                               (ui_chinese ? "兼容运行" : "compat runtime") :
                               strcmp(e->kind, "legacy-adapter") == 0 ?
                               (ui_chinese ? "旧版适配" : "legacy adapter") :
                               (ui_chinese ? "原生程序" : "native program");
            char meta[240];
            snprintf(meta, sizeof(meta), "%s · %s / %s", kind, e->package, e->profile);
            draw_line(38, y + 21, e->label, 19,
                      disabled ? colour(145, 155, 165) :
                      is_selected ? colour(255, 255, 255) : colour(216, 226, 235),
                      w - 210);
            draw_line(38, y + 39, meta, 14, colour(178, 196, 210), w - 210);
            if (entry_is_default(e)) {
                draw_badge(w - 30, y + 13, ui_chinese ? "默认" : "DEFAULT", 14,
                           colour(243, 194, 104), colour(28, 32, 38));
            } else if (disabled) {
                draw_badge(w - 30, y + 13, ui_chinese ? "已禁用" : "DISABLED", 13,
                           colour(96, 68, 46), colour(238, 190, 140));
            }
        } else {
            int action = index - entry_count;
            int src = source_entry_index();
            const char *src_label = src >= 0 ? entries[src].label : NULL;
            char hotkey_disp[80];
            char hotkey_label[128];
            const char *label;
            if (action == 0) {
                label = ui_chinese ? "新建配置…" : "Create profile...";
            } else if (action == 1) {
                label = ui_chinese ? "BaseOS 诊断" : "BaseOS diagnostics";
            } else if (action == 2) {
                label = ui_chinese ? "语言：中文（按 A 切换 English）" :
                                     "Language: English (press A for 中文)";
            } else {
                format_selector_key_display(current_selector_key, hotkey_disp, sizeof(hotkey_disp));
                snprintf(hotkey_label, sizeof(hotkey_label),
                         ui_chinese ? "启动快捷键：%s" : "Boot hotkey: %s", hotkey_disp);
                label = hotkey_label;
            }
            char detail[220];
            if (action == 0) {
                if (src_label && source_supports_profiles())
                    snprintf(detail, sizeof(detail),
                             ui_chinese ? "为 %s 新建配置（左右键切换来源）" :
                                          "New profile for %s (left/right changes it)",
                             src_label);
                else
                    snprintf(detail, sizeof(detail),
                             ui_chinese ? "先把光标停在托管或兼容前端上再操作" :
                                          "Select a managed or compatible frontend first");
            } else if (action == 1) {
                snprintf(detail, sizeof(detail),
                         ui_chinese ? "系统、存储、电池与实体按键测试" :
                                      "System, storage, battery and button tests");
            } else if (action == 2) {
                snprintf(detail, sizeof(detail),
                         ui_chinese ? "切换诊断页和前端选择的显示语言" :
                                      "Change the language of selector and diagnostics");
            } else {
                snprintf(detail, sizeof(detail),
                         ui_chinese ? "按 A 录制任意键，左右键切换，START 恢复默认 L1/R1" :
                                      "Press A to bind any key, Left/Right to cycle, START to reset");
            }
            draw_text(38, y + 20, label, 19,
                      is_selected ? colour(255, 255, 255) :
                      action >= 1 ? colour(192, 208, 220) : colour(123, 220, 194));
            draw_line(38, y + 38, detail, 13, colour(160, 180, 196), w - 75);
        }
    }
    if (entry_count == 0) {
        draw_text(30, 400, ui_chinese ?
                  "没有找到兼容的前端，请把前端放进 Frontends/" :
                  "No compatible frontend found. Copy one into Frontends/.",
                  15, colour(240, 190, 112));
    }
    draw_footer(ui_chinese ?
        "A 启动  START 默认  SELECT 启停  L1 删配置  Y 改配置名  R1 改前端名  X 删前端" :
        "A Launch  START Default  SELECT On/off  L1 Profile  Y Profile name  R1 Frontend  X Delete");
}

static void render_confirm(void)
{
    int w = fb_lw(), h = fb_lh();
    draw_header("Confirm removal", "This cannot be undone");
    Frontend *e = selected < entry_count ? &entries[selected] : NULL;
    if (e) {
        draw_text(30, 145, confirm_action == CONFIRM_PROFILE ?
                  "Remove this configuration profile?" : "Delete this frontend package?",
                  20, colour(245,248,252));
        draw_line(30, 185, e->label, 19, colour(240,240,240), w - 60);
        draw_line(30, 217, e->package, 15, colour(170,190,205), w - 60);
        draw_line(30, 270, confirm_action == CONFIRM_PROFILE ?
                  "The shared program and other profiles will remain." :
                  "All profiles and this program folder will be removed.",
                  15, colour(215,225,235), w - 60);
        draw_text(30, 300, "Games, Saves and private instance data are preserved.",
                  14, colour(100,210,180));
    }
    draw_footer("A Confirm   B Cancel");
    (void)h;
}

static void render_diagnostics(void)
{
    struct utsname u;
    int w = fb_lw();
    char line[160];
    draw_header("System diagnostics", diag_subtitle);
    draw_text(28, 104, "Device", 16, colour(123,192,180));
    draw_line(200, 104, ui_chinese ? diag_device_zh : diag_device_en, 17, colour(236,242,247), w - 230);
    if (uname(&u) == 0) {
        draw_text(28, 140, "Kernel", 16, colour(123,192,180));
        draw_line(200, 140, u.release, 16, colour(236,242,247), w - 230);
    }
    draw_text(28, 176, ui_chinese ? "前端配置" : "Frontend catalog", 16, colour(123,192,180));
    snprintf(line, sizeof(line), ui_chinese ? "%d 个可用配置" : "%d available profile(s)", entry_count);
    draw_text(200, 176, line, 16, colour(236,242,247));

    int mounted = 0;
    FILE *fp = fopen("/proc/mounts", "r");
    if (fp) {
        char row[512];
        while (fgets(row, sizeof(row), fp))
            if (strstr(row, " /mnt/sdcard ")) { mounted = 1; break; }
        fclose(fp);
    }
    draw_text(28, 212, ui_chinese ? "存储卡" : "Storage", 16, colour(123,192,180));
    draw_text(200, 212, mounted ? (ui_chinese ? "已挂载，可读写" : "/mnt/sdcard mounted") :
              (ui_chinese ? "未检测到存储卡" : "No user-data card mounted"),
              16, colour(236,242,247));

    fp = fopen("/sys/class/power_supply/axp2202-battery/capacity", "r");
    char battery[32] = "?";
    if (fp) {
        if (fgets(battery, sizeof(battery), fp)) battery[strcspn(battery, "\r\n")] = 0;
        fclose(fp);
    }
    draw_text(28, 248, ui_chinese ? "电量" : "Battery", 16, colour(123,192,180));
    snprintf(line, sizeof(line), "%s%%", battery);
    draw_text(200, 248, line, 16, colour(236,242,247));
    draw_text(28, 284, ui_chinese ? "启动日志" : "Boot log", 16, colour(123,192,180));
    draw_line(200, 284, "/mnt/sdcard/baseos-boot.log", 16,
              colour(236,242,247), w - 230);

    draw_line(28, 316, ui_chinese ?
              "USB 存储：先接数据线，传完后可直接拔线" :
              "USB storage: connect the cable, unplug when transfers finish",
              14, colour(157,177,194), w - 56);

    const char *actions[2] = {
        ui_chinese ? "按键测试" : "BUTTON TEST",
        ui_chinese ? "USB 存储模式" : "USB STORAGE MODE"
    };
    const char *details[2] = {
        ui_chinese ? "测试实体按键、扳机和左右摇杆" : "Test buttons, triggers and both analog sticks",
        ui_chinese ? "重启后电脑上会出现这个卡" :
                     "The card appears on the computer after a restart"
    };
    for (int i = 0; i < 2; ++i) {
        int y = 334 + i * 42;
        int active = diagnostics_selection == i;
        fill_rect(22, y, w - 44, 38,
                  active ? colour(24,77,77) : colour(17,27,39));
        if (active) fill_rect(22, y, 6, 38, colour(54,220,185));
        draw_text(42, y + 17, actions[i], 17, colour(255,255,255));
        draw_line(250, y + 24, details[i], 12, colour(195,215,225), w - 280);
    }
    draw_footer(ui_chinese ?
        "上下选择  A 确认  B 返回前端选择  L1 切换 English  START 刷新" :
        "UP/DOWN Select  A Open  B Selector  L1 Switch to 中文  START Refresh");
}

static const char *input_key_name(int key)
{
    if (h700_keys) {
        switch (key) {
        case BTN_WEST: return "L1";
        case BTN_Z: return "R1";
        case BTN_SELECT: return "L2";
        case BTN_START: return "R2";
        case BTN_TL: return "Select";
        case BTN_TR: return "Start";
        case BTN_TL2: return "Menu";
        case BTN_SOUTH: return "A";
        case BTN_EAST: return "B";
        /* The vendor DT wires the printed X to BTN_NORTH and the printed Y to
         * BTN_C, the opposite of the usual naming. Report what the shell says,
         * or the prompts send the user to the wrong button. */
        case BTN_NORTH: return "X";
        case BTN_C: return "Y";
        case BTN_TR2:
        case BTN_THUMBL: return "L3 / Left stick click";
        case BTN_MODE:
        case BTN_THUMBR: return "R3 / Right stick click";
        case TEST_AXIS_LX: return "Left stick X axis";
        case TEST_AXIS_LY: return "Left stick Y axis";
        case TEST_AXIS_RX: return "Right stick X axis";
        case TEST_AXIS_RY: return "Right stick Y axis";
        case KEY_UP: case BTN_DPAD_UP: return "D-pad Up";
        case KEY_DOWN: case BTN_DPAD_DOWN: return "D-pad Down";
        case KEY_LEFT: case BTN_DPAD_LEFT: return "D-pad Left";
        case KEY_RIGHT: case BTN_DPAD_RIGHT: return "D-pad Right";
        default: return "Other input";
        }
    }
    switch (key) {
    case BTN_WEST: return "X / West";
    case BTN_Z: return "R1";
    case BTN_TL: return "L1 / Select";
    case BTN_TR: return "R1 / Start";
    case BTN_TL2: return "L2 / Menu";
    case BTN_TR2: return "R2";
    case BTN_SOUTH: return "A";
    case BTN_EAST: return "B";
    case BTN_C: return "C";
    case BTN_NORTH: return "Y";
    case BTN_START: return "Start";
    case BTN_SELECT: return "Select";
    case BTN_MODE: return "Mode";
    case BTN_THUMBL: return "L3 / Left stick click";
    case BTN_THUMBR: return "R3 / Right stick click";
    case TEST_AXIS_LX: return "Left stick X axis";
    case TEST_AXIS_LY: return "Left stick Y axis";
    case TEST_AXIS_RX: return "Right stick X axis";
    case TEST_AXIS_RY: return "Right stick Y axis";
    case KEY_UP: case BTN_DPAD_UP: return "D-pad Up";
    case KEY_DOWN: case BTN_DPAD_DOWN: return "D-pad Down";
    case KEY_LEFT: case BTN_DPAD_LEFT: return "D-pad Left";
    case KEY_RIGHT: case BTN_DPAD_RIGHT: return "D-pad Right";
    default: return "Other input";
    }
}

static void draw_disc(int cx, int cy, int radius, uint32_t fill)
{
    for (int y = -radius; y <= radius; ++y)
        for (int x = -radius; x <= radius; ++x)
            if (x * x + y * y <= radius * radius)
                put_pixel(cx + x, cy + y, fill);
}

static void draw_button_tile(int cx, int cy, int width, int height,
                             const char *label, int active)
{
    uint32_t bg = active ? colour(35, 174, 150) : colour(38, 54, 70);
    uint32_t fg = active ? colour(255, 255, 255) : colour(195, 210, 222);
    fill_rect(cx - width / 2, cy - height / 2, width, height, bg);
    int tw = text_width(label, 13);
    draw_text(cx - tw / 2, cy + 5, label, 13, fg);
}

static void draw_stick(int cx, int cy, const char *label, int active)
{
    uint32_t rim = active ? colour(50, 220, 180) : colour(91, 112, 130);
    draw_disc(cx, cy, 30, rim);
    draw_disc(cx, cy, 23, colour(20, 32, 46));
    draw_disc(cx, cy, 9, active ? colour(50, 220, 180) : colour(125, 145, 160));
    int tw = text_width(label, 13);
    draw_text(cx - tw / 2, cy + 52, label, 13,
              active ? colour(110, 245, 212) : colour(195, 210, 222));
}

static const char *const text_keyboard_keys[46] = {
    "1","2","3","4","5","6","7","8","9","0",
    "q","w","e","r","t","y","u","i","o","p",
    "a","s","d","f","g","h","j","k","l","-",
    "z","x","c","v","b","n","m","_",".","'",
    "CAP","SPACE","BKSP","CLEAR","DONE","CANCEL"
};

static void begin_profile_text_entry(int mode)
{
    int index = source_entry_index();
    if (index < 0 || !source_supports_profiles()) {
        set_status("Select a managed or compatible profile first");
        return;
    }
    text_entry_mode = mode;
    text_entry_cursor = 0;
    text_entry_caps = 0;
    text_entry[0] = 0;
    if (mode == TEXT_ENTRY_RENAME_PROFILE) {
        if (read_config_value(entries[index].profile_config, "display_name",
                              text_entry, sizeof(text_entry)) != 0)
            snprintf(text_entry, sizeof(text_entry), "%s", entries[index].profile);
    } else if (mode == TEXT_ENTRY_RENAME_PACKAGE) {
        snprintf(text_entry, sizeof(text_entry), "%s", entries[index].package);
    }
    page_diagnostics = 3;
    set_status(mode == TEXT_ENTRY_CREATE_PROFILE ?
               "Enter a name for the new profile" :
               mode == TEXT_ENTRY_RENAME_PROFILE ?
               "Enter the new profile name" :
               "Enter the new frontend folder name");
}

static int make_profile_id(const Frontend *entry, const char *name,
                           char *id, size_t capacity)
{
    char base[23];
    size_t used = 0;
    int previous_dash = 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p) {
        if (isalnum(*p)) {
            if (used < sizeof(base) - 1)
                base[used++] = (char)tolower(*p);
            previous_dash = 0;
        } else if (used && !previous_dash && used < sizeof(base) - 1) {
            base[used++] = '-';
            previous_dash = 1;
        }
    }
    while (used && base[used - 1] == '-') --used;
    if (!used) {
        memcpy(base, "profile", 7);
        used = 7;
    }
    base[used] = 0;

    for (int serial = 1; serial < 1000; ++serial) {
        char candidate[23], suffix[8] = "";
        size_t base_len = used;
        if (serial > 1) {
            snprintf(suffix, sizeof(suffix), "-%d", serial);
            size_t suffix_len = strlen(suffix);
            if (base_len + suffix_len > 22) base_len = 22 - suffix_len;
        }
        memcpy(candidate, base, base_len);
        candidate[base_len] = 0;
        strncat(candidate, suffix, sizeof(candidate) - strlen(candidate) - 1);
        char path[FIELD * 2];
        char profile_directory[FIELD * 2];
        if (strcmp(entry->kind, "compat") == 0) {
            if (snprintf(profile_directory, sizeof(profile_directory),
                         "%s/.baseos/compat/%s", entry->root, entry->package) >=
                (int)sizeof(profile_directory))
                return -1;
        } else {
            snprintf(profile_directory, sizeof(profile_directory), "%s",
                     entry->package_dir);
        }
        if (snprintf(path, sizeof(path), "%s/profiles/%s.conf",
                     profile_directory, candidate) >= (int)sizeof(path))
            return -1;
        if (access(path, F_OK) != 0) {
            snprintf(id, capacity, "%s", candidate);
            return 0;
        }
    }
    return -1;
}

static void finish_profile_text_entry(void)
{
    int index = source_entry_index();
    if (index < 0 || !source_supports_profiles()) {
        set_status("Selected profile is no longer available");
        return;
    }
    size_t length = strlen(text_entry);
    while (length && text_entry[length - 1] == ' ')
        text_entry[--length] = 0;
    size_t first = 0;
    while (text_entry[first] == ' ') ++first;
    if (first) memmove(text_entry, text_entry + first, strlen(text_entry + first) + 1);
    if (!text_entry[0]) {
        set_status("Profile name cannot be empty");
        return;
    }

    Frontend *entry = &entries[index];
    selected = index;
    if (text_entry_mode == TEXT_ENTRY_CREATE_PROFILE) {
        char profile_id[23], new_id[64];
        if (make_profile_id(entry, text_entry, profile_id, sizeof(profile_id)) != 0) {
            set_status("Could not generate a unique profile ID");
            return;
        }
        if (run_manager_args("create-profile", entry->id, profile_id, text_entry) != 0) {
            set_status("Profile creation failed; check the profile name");
            return;
        }
        snprintf(new_id, sizeof(new_id), "%s--%s", entry->package, profile_id);
        text_entry_mode = TEXT_ENTRY_NONE;
        page_diagnostics = 0;
        snprintf(profile_source_id, sizeof(profile_source_id), "%s", new_id);
        reload_catalog();
        int created = find_entry_by_id(new_id);
        if (created >= 0) selected = created;
        set_status("Profile created");
    } else if (text_entry_mode == TEXT_ENTRY_RENAME_PROFILE) {
        if (run_manager_args("rename-profile", entry->id, text_entry, NULL) != 0) {
            set_status("Profile rename failed; check the profile name");
            return;
        }
        text_entry_mode = TEXT_ENTRY_NONE;
        page_diagnostics = 0;
        reload_catalog();
        int renamed = find_entry_by_id(profile_source_id);
        if (renamed >= 0) selected = renamed;
        set_status("Profile renamed");
    } else if (text_entry_mode == TEXT_ENTRY_RENAME_PACKAGE) {
        /* The entry pointer dies with the catalog reload below, so keep the
         * identifiers before renaming. A managed package changes its profile
         * ids; a compatibility package keeps them and only the folder moves. */
        char kept_profile[64], renamed_id[64], previous_id[64];
        snprintf(kept_profile, sizeof(kept_profile), "%s", entry->profile);
        snprintf(previous_id, sizeof(previous_id), "%s", entry->id);
        if (run_manager_args("rename-package", entry->id, text_entry, NULL) != 0) {
            set_status("Frontend rename failed; check the name");
            return;
        }
        text_entry_mode = TEXT_ENTRY_NONE;
        page_diagnostics = 0;
        snprintf(renamed_id, sizeof(renamed_id), "%s--%s", text_entry, kept_profile);
        reload_catalog();
        int renamed = find_entry_by_id(previous_id);
        if (renamed < 0) renamed = find_entry_by_id(renamed_id);
        selected = renamed >= 0 ? renamed : index;
        set_status("Frontend renamed");
    }
}

static void handle_text_entry_key(int key)
{
    int row = text_entry_cursor / 10;
    int col = text_entry_cursor % 10;
    if (key == KEY_UP || key == KEY_DOWN || key == KEY_LEFT || key == KEY_RIGHT) {
        if (key == KEY_UP && row > 0) --row;
        else if (key == KEY_DOWN && row < 4) ++row;
        else if (key == KEY_LEFT && col > 0) --col;
        else if (key == KEY_RIGHT && col < (row == 4 ? 5 : 9)) ++col;
        if (row == 4 && col > 5) col = 5;
        text_entry_cursor = row * 10 + col;
        return;
    }
    if (key == BTN_EAST) {
        size_t len = strlen(text_entry);
        if (len) text_entry[len - 1] = 0;
        return;
    }
    if (key == BTN_TL2) {
        text_entry_mode = TEXT_ENTRY_NONE;
        page_diagnostics = 0;
        set_status("Cancelled");
        return;
    }
    if (baseos_is_start_key(key)) {
        finish_profile_text_entry();
        return;
    }
    if (key != BTN_SOUTH) return;

    const char *selected_key = text_keyboard_keys[text_entry_cursor];
    if (strcmp(selected_key, "CAP") == 0) {
        text_entry_caps = !text_entry_caps;
    } else if (strcmp(selected_key, "SPACE") == 0) {
        size_t len = strlen(text_entry);
        if (len < sizeof(text_entry) - 1) {
            text_entry[len] = ' ';
            text_entry[len + 1] = 0;
        }
    } else if (strcmp(selected_key, "BKSP") == 0) {
        size_t len = strlen(text_entry);
        if (len) text_entry[len - 1] = 0;
    } else if (strcmp(selected_key, "CLEAR") == 0) {
        text_entry[0] = 0;
    } else if (strcmp(selected_key, "DONE") == 0) {
        finish_profile_text_entry();
    } else if (strcmp(selected_key, "CANCEL") == 0) {
        text_entry_mode = TEXT_ENTRY_NONE;
        page_diagnostics = 0;
        set_status("Cancelled");
    } else {
        size_t len = strlen(text_entry);
        if (len < sizeof(text_entry) - 1) {
            char ch = selected_key[0];
            if (text_entry_caps && ch >= 'a' && ch <= 'z')
                ch = (char)toupper((unsigned char)ch);
            text_entry[len] = ch;
            text_entry[len + 1] = 0;
        }
    }
}

static void render_text_entry(void)
{
    int w = fb_lw();
    draw_header(text_entry_mode == TEXT_ENTRY_CREATE_PROFILE ?
                "Create frontend profile" :
                text_entry_mode == TEXT_ENTRY_RENAME_PROFILE ?
                "Rename frontend profile" : "Rename frontend folder",
                "On-device keyboard");
    draw_text(28, 110, text_entry_mode == TEXT_ENTRY_RENAME_PACKAGE ?
              (ui_chinese ? "前端文件夹名" : "Frontend folder name") :
              (ui_chinese ? "配置名称" : "Profile name"), 16,
              colour(123,192,180));
    fill_rect(24, 124, w - 48, 44, colour(23, 39, 54));
    draw_line(38, 153, text_entry, 22, colour(255,255,255), w - 76);
    int cell_w = (w - 60) / 10;
    for (int i = 0; i < 46; ++i) {
        int row = i / 10;
        int col = i % 10;
        int cx = 30 + col * cell_w + cell_w / 2;
        int cy = 208 + row * 42;
        int width = cell_w - 4;
        if (row == 4 && col >= 4) width = cell_w - 4;
        /* The keyboard types in upper case when CAP is on, so the keycaps
         * have to show it too; function keys keep their labels. */
        const char *key_label = text_keyboard_keys[i];
        char caps_label[2];
        if (text_entry_caps && strlen(key_label) == 1 &&
            key_label[0] >= 'a' && key_label[0] <= 'z') {
            caps_label[0] = (char)toupper((unsigned char)key_label[0]);
            caps_label[1] = 0;
            key_label = caps_label;
        }
        draw_button_tile(cx, cy, width, 32, key_label,
                         i == text_entry_cursor ||
                         (text_entry_caps && strcmp(text_keyboard_keys[i], "CAP") == 0));
    }
    draw_footer(ui_chinese ?
        "方向键 移动  A 输入  B 退格  START 保存  MENU 退出" :
        "D-pad Move  A Select  B Backspace  START Save  MENU Exit");
}

static void render_button_test(void)
{
    int w = fb_lw();
    int cx = w / 2;
    int dpad_x = w * 22 / 100;
    int face_x = w * 78 / 100;
    int left_stick_x = w * 40 / 100;
    int right_stick_x = w * 60 / 100;
    int cy = 250;
    int stick_y = 345;
    const char *name = last_tested_key < 0 ?
                       (ui_chinese ? "等待按键" : "Waiting for input") :
                       input_key_name(last_tested_key);
    /* The last key belongs in the header: the bottom of the page is already
     * taken by the stick labels and the footer. */
    draw_header("Button test", name);
    draw_text(28, 100, ui_chinese ?
              "逐个按下按键，对应的格子会亮起" :
              "Press each control; the matching key lights up.", 16,
              colour(225,235,243));

    /* Shoulder controls and the device-specific H700 labels. */
    draw_button_tile(w * 15 / 100, 140, 76, 30, "L2", last_tested_key == BTN_SELECT);
    draw_button_tile(w * 30 / 100, 140, 76, 30, "L1", last_tested_key == BTN_WEST);
    draw_button_tile(w * 70 / 100, 140, 76, 30, "R1", last_tested_key == BTN_Z);
    draw_button_tile(w * 85 / 100, 140, 76, 30, "R2", last_tested_key == BTN_START);

    /* Select / Menu / Start cluster. */
    draw_button_tile(cx - 78, 186, 70, 28, "SELECT", last_tested_key == BTN_TL);
    draw_button_tile(cx, 186, 70, 28, "MENU", last_tested_key == BTN_TL2);
    draw_button_tile(cx + 78, 186, 70, 28, "START", last_tested_key == BTN_TR);

    /* Four-way D-pad. */
    draw_button_tile(dpad_x, cy - 32, 42, 30, "UP",
                     last_tested_key == KEY_UP);
    draw_button_tile(dpad_x, cy + 32, 42, 30, "DOWN",
                     last_tested_key == KEY_DOWN);
    draw_button_tile(dpad_x - 40, cy, 42, 30, "LEFT",
                     last_tested_key == KEY_LEFT);
    draw_button_tile(dpad_x + 40, cy, 42, 30, "RIGHT",
                     last_tested_key == KEY_RIGHT);

    /* Face buttons, labelled with the printed names in the Nintendo layout
     * used by this shell: X on top, Y on the left, A on the right, B below. */
    draw_button_tile(face_x, cy - 36, 42, 30, "X", last_tested_key == BTN_NORTH);
    draw_button_tile(face_x - 42, cy, 42, 30, "Y", last_tested_key == BTN_C);
    draw_button_tile(face_x + 42, cy, 42, 30, "A", last_tested_key == BTN_SOUTH);
    draw_button_tile(face_x, cy + 36, 42, 30, "B", last_tested_key == BTN_EAST);

    /* Analog sticks and their push buttons are shown even on models without
     * physical sticks, so the same page documents the full H700 control set. */
    draw_stick(left_stick_x, stick_y, "L3 / LEFT STICK",
               baseos_is_l3_key(last_tested_key, h700_keys) ||
               last_tested_key == TEST_AXIS_LX || last_tested_key == TEST_AXIS_LY);
    draw_stick(right_stick_x, stick_y, "R3 / RIGHT STICK",
               baseos_is_r3_key(last_tested_key, h700_keys) ||
               last_tested_key == TEST_AXIS_RX || last_tested_key == TEST_AXIS_RY);

    draw_footer(ui_chinese ?
        "退出：按住 SELECT + START（先按一个再按另一个也可以）" :
        "Exit: hold SELECT + START (press one, then the other)");
}

static void render_text_entry(void);

static void render_hotkey_capture(void)
{
    int w = fb_lw();
    char hotkey_disp[80];
    char cur_line[128];
    format_selector_key_display(current_selector_key, hotkey_disp, sizeof(hotkey_disp));
    snprintf(cur_line, sizeof(cur_line),
             ui_chinese ? "当前：%s" : "Current: %s", hotkey_disp);
    draw_header("Boot selector hotkey", cur_line);
    draw_line(28, 140,
              ui_chinese ? "请按下要设为开机前端选择快捷键的实体按键" :
                           "Press any physical button to bind as the boot hotkey",
              19, colour(245, 248, 252), w - 56);
    draw_line(28, 185,
              ui_chinese ? "开机按住该键即可进入前端选择界面（写入 TF1/baseos.conf）。" :
                           "Hold this button at power-on to open the selector (saved to baseos.conf).",
              15, colour(178, 196, 210), w - 56);
    draw_line(28, 225,
              ui_chinese ? "MENU 键保留给 USB 存储模式，按下 MENU 可取消设置。" :
                           "MENU is reserved for USB storage mode; press MENU to cancel.",
              15, colour(243, 194, 104), w - 56);
    draw_line(28, 265,
              ui_chinese ? "冷启动仅支持实体 GPIO 按键（不支持模拟摇杆与 L3/R3）。" :
                           "Cold boot supports GPIO buttons only (analog sticks and L3/R3 excluded).",
              14, colour(157, 177, 194), w - 56);
    draw_footer(ui_chinese ?
        "任意 GPIO 按键 绑定并保存   MENU 取消" :
        "Any GPIO button Bind & Save   MENU Cancel");
}

static void render(void)
{
    if (page_diagnostics == 1) render_diagnostics();
    else if (page_diagnostics == 2) render_button_test();
    else if (page_diagnostics == 3) render_text_entry();
    else if (page_diagnostics == 4) render_hotkey_capture();
    else if (confirm_mode) render_confirm();
    else render_selector();
    /* Compose off-screen, then update the visible framebuffer in one copy. */
    if (fb_mem && fb_canvas && fb_frame_size)
        memcpy(fb_mem, fb_canvas, fb_frame_size);
}

static int next_key(int timeout_ms)
{
    struct pollfd pfd[MAX_INPUTS];
    if (!input_count && !open_inputs()) { usleep(200000); return -1; }
    for (int i = 0; i < input_count; ++i) {
        pfd[i].fd = inputs[i].fd;
        pfd[i].events = POLLIN;
        pfd[i].revents = 0;
    }
    int n = poll(pfd, (nfds_t)input_count, timeout_ms);
    if (n <= 0) return -1;
    for (int i = 0; i < input_count; ++i) {
        if (!(pfd[i].revents & POLLIN)) continue;
        struct input_event ev;
        while (read(inputs[i].fd, &ev, sizeof(ev)) == sizeof(ev)) {
            if (ev.type == EV_KEY) note_key_event(ev.code, ev.value);
            if (ev.type == EV_ABS) {
                int stick_key = baseos_map_stick_event(&inputs[i].state,
                                                       ev.code, ev.value);
                if (stick_key >= 0 && page_diagnostics == 2) return stick_key;
            }
            int key = baseos_map_input_event(&inputs[i].state,
                                             ev.type, ev.code, ev.value);
            if (key >= 0) return key;
        }
    }
    return -1;
}

static const char *frontend_delete_action(const Frontend *entry)
{
    if (strcmp(entry->kind, "managed") == 0) return "uninstall-package";
    if (strcmp(entry->kind, "compat") == 0) return "delete-compat";
    if (strcmp(entry->kind, "legacy-adapter") == 0) return "delete-legacy-adapter";
    return NULL;
}

static void remember_profile_source(int index)
{
    if (index >= 0 && index < entry_count)
        snprintf(profile_source_id, sizeof(profile_source_id), "%s", entries[index].id);
}

/* Create/Rename act on one frontend, and picking that frontend must not depend
 * on where the cursor happened to rest last. The row shows the current source
 * and the left/right keys walk it, so the choice is visible and deliberate. */
static int profile_source_usable(const Frontend *entry)
{
    return strcmp(entry->status, "disabled") != 0 &&
           (strcmp(entry->kind, "managed") == 0 ||
            strcmp(entry->kind, "compat") == 0);
}

static void cycle_profile_source(int direction)
{
    if (entry_count <= 0) return;
    int start = source_entry_index();
    if (start < 0) start = 0;
    for (int step = 1; step <= entry_count; ++step) {
        int index = (start + direction * step) % entry_count;
        if (index < 0) index += entry_count;
        if (profile_source_usable(&entries[index])) {
            remember_profile_source(index);
            return;
        }
    }
}

static void handle_selector_key(int key)
{
    if (confirm_mode) {
        if (key == BTN_EAST) {
            confirm_mode = CONFIRM_NONE;
            set_status("Cancelled");
            return;
        }
        if (key == BTN_SOUTH && selected < entry_count) {
            Frontend *e = &entries[selected];
            const char *action = confirm_action == CONFIRM_PROFILE ?
                                 "uninstall" : frontend_delete_action(e);
            if (action && run_manager(action, e->id) == 0)
                set_status(confirm_action == CONFIRM_PROFILE ?
                           "Profile removed successfully" : "Frontend removed successfully");
            else
                set_status("Removal failed; manager rejected the operation");
            confirm_mode = CONFIRM_NONE;
            reload_catalog();
        }
        return;
    }

    if (key == KEY_UP || key == BTN_DPAD_UP) {
        /* The list wraps: UP on the first row lands on the last one. Moving
         * the cursor must not retarget the "create profile" source: that
         * choice belongs to the row and is changed with left/right only. */
        selected = selected > 0 ? selected - 1 : selector_item_count() - 1;
    } else if (key == KEY_DOWN || key == BTN_DPAD_DOWN) {
        selected = selected + 1 < selector_item_count() ? selected + 1 : 0;
    } else if ((key == KEY_LEFT || key == BTN_DPAD_LEFT) &&
               selected == entry_count) {
        cycle_profile_source(-1);
    } else if ((key == KEY_RIGHT || key == BTN_DPAD_RIGHT) &&
               selected == entry_count) {
        cycle_profile_source(1);
    } else if ((key == KEY_LEFT || key == BTN_DPAD_LEFT) &&
               selected == entry_count + 3) {
        cycle_selector_key(-1);
    } else if ((key == KEY_RIGHT || key == BTN_DPAD_RIGHT) &&
               selected == entry_count + 3) {
        cycle_selector_key(1);
    } else if (key == BTN_EAST) {
        running = 0;
    } else if (key == BTN_SOUTH) {
        if (selected < entry_count) {
            if (strcmp(entries[selected].status, "disabled") != 0) {
                if (write_selection(entries[selected].id) == 0)
                    running = 0;
                else
                    set_status("Unable to write one-boot selection");
            } else {
                set_status("Enable this frontend before launching");
            }
        } else if (selected == entry_count) {
            begin_profile_text_entry(TEXT_ENTRY_CREATE_PROFILE);
        } else if (selected == entry_count + 1) {
            page_diagnostics = 1;
            diagnostics_selection = 0;
            set_status("Diagnostics");
        } else if (selected == entry_count + 2) {
            toggle_ui_language();
        } else if (selected == entry_count + 3) {
            page_diagnostics = 4;
            set_status("Press any button to bind (MENU to cancel)");
        }
    } else if (baseos_is_start_key(key)) {
        if (selected == entry_count + 3) {
            (void)save_selector_key("L1,R1");
        } else if (selected < entry_count && strcmp(entries[selected].status,"disabled") != 0) {
            if (run_manager("set-default", entries[selected].id) == 0 &&
                write_selection(entries[selected].id) == 0) {
                set_status("Default saved");
                running = 0;
            } else {
                set_status("Could not save default profile");
            }
        }
    } else if (baseos_is_select_key(key)) {
        if (selected < entry_count) {
            const char *action = strcmp(entries[selected].status,"disabled") == 0 ?
                                 "enable-package" : "disable-package";
            if (run_manager(action, entries[selected].id) == 0) {
                set_status("Frontend status updated");
                reload_catalog();
            } else {
                set_status("Could not change frontend status");
            }
        }
    } else if (key == BTN_WEST) {
        if (selected < entry_count && (strcmp(entries[selected].kind,"managed") == 0 ||
            strcmp(entries[selected].kind,"compat") == 0)) {
            remember_profile_source(selected);
            confirm_action = CONFIRM_PROFILE;
            confirm_mode = 1;
        }
    } else if (key == BTN_C) {
        /* Printed Y: rename the selected profile, the way X deletes. */
        if (selected < entry_count && (strcmp(entries[selected].kind,"managed") == 0 ||
            strcmp(entries[selected].kind,"compat") == 0)) {
            remember_profile_source(selected);
            begin_profile_text_entry(TEXT_ENTRY_RENAME_PROFILE);
        }
    } else if (key == BTN_Z) {
        /* Printed R1: rename the frontend folder itself. */
        if (selected < entry_count && (strcmp(entries[selected].kind,"managed") == 0 ||
            strcmp(entries[selected].kind,"compat") == 0)) {
            remember_profile_source(selected);
            begin_profile_text_entry(TEXT_ENTRY_RENAME_PACKAGE);
        }
    } else if (key == BTN_NORTH) {
        if (selected < entry_count && frontend_delete_action(&entries[selected])) {
            remember_profile_source(selected);
            confirm_action = CONFIRM_PACKAGE;
            confirm_mode = 1;
        }
    }
}

static void handle_text_entry_key(int key);

static void handle_diagnostics_key(int key)
{
    if (page_diagnostics == 1) {
        if (key == KEY_UP || key == BTN_DPAD_UP || key == KEY_DOWN || key == BTN_DPAD_DOWN) {
            diagnostics_selection = 1 - diagnostics_selection;
        } else if (key == BTN_WEST) {
            toggle_ui_language();
        } else if (key == BTN_SOUTH) {
            if (diagnostics_selection == 0) {
                page_diagnostics = 2;
                last_tested_key = -1;
                last_select_ms = 0;
                for (int i = 0; i < input_count; ++i)
                    baseos_reset_stick_state(&inputs[i].state);
                set_status("Press buttons and move sticks; hold SELECT then START to exit");
            } else {
                request_usb_storage_mode();
            }
        } else if (key == BTN_EAST) {
            page_diagnostics = 0;
            set_status("Frontend selector");
        } else if (baseos_is_start_key(key)) {
            reload_catalog();
            set_status("Diagnostics refreshed");
        }
    } else if (page_diagnostics == 2) {
        /* A and B are testable inputs, so leaving needs a deliberate chord.
         * The two presses rarely land in the same event: accept either order,
         * as long as the second one follows within a little over a second. */
        long long now = now_ms();
        int select_down = key_is_down(BTN_TL) || key_is_down(BTN_SELECT);
        int start_down = key_is_down(BTN_TR) || key_is_down(BTN_START);
        int chord = 0;
        if (baseos_is_select_key(key)) {
            last_select_ms = now;
            chord = start_down;
        } else if (baseos_is_start_key(key)) {
            chord = select_down ||
                    (last_select_ms && now - last_select_ms <= 1200);
        }
        if (chord) {
            page_diagnostics = 1;
            last_tested_key = -1;
            last_select_ms = 0;
            set_status("Diagnostics");
        } else {
            last_tested_key = key;
        }
    } else if (page_diagnostics == 3) {
        handle_text_entry_key(key);
    } else if (page_diagnostics == 4) {
        if (key == BTN_TL2 || (!h700_keys && key == BTN_MODE)) {
            page_diagnostics = 0;
            set_status("Cancelled");
        } else {
            const char *token = baseos_key_to_selector_token(key, h700_keys);
            if (token) {
                (void)save_selector_key(token);
                page_diagnostics = 0;
            } else {
                set_status("Unsupported key; press a GPIO button or MENU to cancel");
            }
        }
    }
}

static void detect_key_layout(void)
{
    FILE *fp = fopen("/etc/baseos-release", "r");
    char line[160];
    if (!fp) return;  /* every current target is H700; keep the vendor layout */
    while (fgets(line, sizeof(line), fp)) {
        line[strcspn(line, "\r\n")] = 0;
        if (strncmp(line, "BASEOS_PLATFORM=", 16) != 0) continue;
        h700_keys = strcmp(line + 16, "h700") == 0;
        break;
    }
    fclose(fp);
}

static int run_ui(void)
{
    load_ui_language();
    if (framebuffer_open() != 0) return 2;
    detect_key_layout();
    signal(SIGINT, stop_ui);
    signal(SIGTERM, stop_ui);
    open_inputs();
    load_catalog();
    load_catalog();
    render();
    while (running) {
        int key = next_key(500);
        if (key < 0) continue;
        if (page_diagnostics) handle_diagnostics_key(key);
        else handle_selector_key(key);
        if (running) render();
    }
    close_inputs();
    if (ft_cjk_face) FT_Done_Face(ft_cjk_face);
    if (ft_face) FT_Done_Face(ft_face);
    if (ft_lib) FT_Done_FreeType(ft_lib);
    free(fb_canvas);
    if (fb_mem) munmap(fb_mem, fb_size);
    if (fb_fd >= 0) close(fb_fd);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--boot-held") == 0)
        return boot_selector_held() ? 0 : 1;
    if (argc == 2 && strcmp(argv[1], "--diagnostics") == 0) {
        page_diagnostics = 1;
        diagnostics_selection = 0;
        return run_ui();
    }
    if (argc == 2 && strcmp(argv[1], "--selector") == 0)
        return run_ui();
    fprintf(stderr, "usage: %s [--selector|--diagnostics|--boot-held]\n", argv[0]);
    return 2;
}
