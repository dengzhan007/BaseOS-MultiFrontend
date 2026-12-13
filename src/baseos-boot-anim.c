// Lightweight framebuffer + ALSA boot animation player for BaseOS (H700).
//
// Reads linkSlot/Config/boot_intro.conf and linkSlot/Metadata/gba_boot.anim
// (+ optional gba_boot.wav) from /mnt/sdcard. Plays a 240x160 RLE RGB565
// animation directly on /dev/fb0 at 60 fps while the frontend initializes in
// parallel, then removes /run/boot-anim.running once both video and audio end.
#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define LOCK_PATH       "/run/boot-anim.running"
#define VIDEO_DONE_PATH "/run/boot-anim.video-done"
#define WORK_LED_PATH   "/sys/class/power_supply/axp2202-battery/work_led"
#define DISP_LCD_SET_BRIGHTNESS   0x102
#define DISP_LCD_GET_BRIGHTNESS   0x103
#define DISP_LCD_BACKLIGHT_ENABLE 0x104
#define WAKE_DEFAULT_BRIGHTNESS   50u
#define WAKE_PREROLL_MS           50
static char g_conf_path[512]  = "/mnt/sdcard/linkSlot/Config/boot_intro.conf";
static char g_state_path[512] = "/mnt/sdcard/linkSlot/Config/slot.state";
static char g_anim_path[512]  = "/mnt/sdcard/linkSlot/Metadata/gba_boot.anim";
static char g_wav_path[512]   = "/mnt/sdcard/linkSlot/Metadata/gba_boot.wav";
static char g_mask_path[512]  = "/mnt/sdcard/linkSlot/Metadata/gba_boot.mask";

static void resolve_paths(const char *override_dir) {
	const char *base = NULL;
	if (override_dir && override_dir[0]) {
		base = override_dir;
	} else if (access("/mnt/sdcard/linkSlot/Metadata/gba_boot.anim", R_OK) == 0) {
		base = "/mnt/sdcard/linkSlot";
	} else if (access("/mnt/sdcard/Frontends/linkslot/linkSlot/Metadata/gba_boot.anim", R_OK) == 0) {
		base = "/mnt/sdcard/Frontends/linkslot/linkSlot";
	} else {
		base = "/mnt/sdcard/linkSlot";
	}
	snprintf(g_conf_path,  sizeof(g_conf_path),  "%s/Config/boot_intro.conf", base);
	snprintf(g_state_path, sizeof(g_state_path), "%s/Config/slot.state", base);
	snprintf(g_anim_path,  sizeof(g_anim_path),  "%s/Metadata/gba_boot.anim", base);
	snprintf(g_wav_path,   sizeof(g_wav_path),   "%s/Metadata/gba_boot.wav", base);
	snprintf(g_mask_path,  sizeof(g_mask_path),  "%s/Metadata/gba_boot.mask", base);
}
#define SCALED_g_wav_path "/tmp/gba_boot_scaled.wav"
#define MAX_ANIM_BYTES  (16u * 1024u * 1024u)
#define MAX_WAV_BYTES   (8u * 1024u * 1024u)
#define MAX_RUN_MS      7000
#define MAX_MASK_BYTES  (8u * 1024u * 1024u)

static int g_woke_display = 0;

static int is_low_battery_discharging(void) {
	char buf[32];
	int cap = 100;
	int fd = open("/sys/class/power_supply/axp2202-battery/capacity", O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		ssize_t n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		if (n > 0) {
			buf[n] = '\0';
			cap = atoi(buf);
		}
	}
	if (cap > 15)
		return 0;
	fd = open("/sys/class/power_supply/axp2202-battery/status", O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		ssize_t n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		if (n > 0) {
			buf[n] = '\0';
			return strncmp(buf, "Discharging", 11) == 0;
		}
	}
	return 0;
}

static void set_work_led(int on) {
	/* Prefer direct GPIO 268 (PI12, RG34XX work_led_ctl) when loader nop'd
	 * bat-power-supply/work_led; fall back to axp2202-battery/work_led on stock boot. */
	if (access("/sys/class/gpio/gpio268/direction", W_OK) != 0) {
		int efd = open("/sys/class/gpio/export", O_WRONLY | O_CLOEXEC);
		if (efd >= 0) {
			(void)write(efd, "268", 3);
			close(efd);
		}
	}
	int gfd = open("/sys/class/gpio/gpio268/direction", O_WRONLY | O_CLOEXEC);
	if (gfd >= 0) {
		(void)write(gfd, on ? "high" : "low", on ? 4 : 3);
		close(gfd);
		return;
	}
	int lfd = open(WORK_LED_PATH, O_WRONLY | O_CLOEXEC);
	if (lfd >= 0) {
		(void)write(lfd, on ? "1\n" : "0\n", 2);
		close(lfd);
	}
}

static void wake_display_and_led(int preroll_ms) {
	if (g_woke_display)
		return;
	g_woke_display = 1;

	/* Turn on power LED and backlight together so they appear synchronized
	 * (respecting DTB pmu_battery_warning_level1=15% so red low_pwr_led shines alone). */
	set_work_led(is_low_battery_discharging() ? 0 : 1);

	int dfd = open("/dev/disp", O_RDWR | O_CLOEXEC);
	if (dfd >= 0) {
		unsigned long args[4] = { 0, 0, 0, 0 };
		int cur = ioctl(dfd, DISP_LCD_GET_BRIGHTNESS, args);
		unsigned long target = (cur > 0 && cur <= 255) ? (unsigned long)cur : WAKE_DEFAULT_BRIGHTNESS;
		args[1] = 0;
		(void)ioctl(dfd, DISP_LCD_BACKLIGHT_ENABLE, args);
		args[1] = target;
		(void)ioctl(dfd, DISP_LCD_SET_BRIGHTNESS, args);
		close(dfd);
	}

	/* Allow ~3 frames (50 ms) for backlight boost/LCD warm-up before frame 0
	 * starts moving so the opening frames are not lost in darkness. */
	if (preroll_ms > 0) {
		struct timespec ts = { 0, (long)preroll_ms * 1000000L };
		nanosleep(&ts, NULL);
	}
}

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) {
	(void)sig;
	g_stop = 1;
}

static uint16_t read_u16_le(const uint8_t *p) {
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_u32_le(const uint8_t *p) {
	return (uint32_t)p[0] |
	       ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

static void trim_inplace(char *s) {
	char *start = s;
	while (*start && isspace((unsigned char)*start))
		start++;
	if (start != s)
		memmove(s, start, strlen(start) + 1);
	size_t n = strlen(s);
	while (n > 0 && isspace((unsigned char)s[n - 1]))
		s[--n] = '\0';
}

static int clampi(int v, int lo, int hi) {
	if (v < lo) return lo;
	if (v > hi) return hi;
	return v;
}

static int64_t monotonic_ns(void) {
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
		return 0;
	return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static void sleep_until_ns(int64_t target_ns) {
	int64_t now = monotonic_ns();
	if (target_ns <= now)
		return;
	int64_t diff = target_ns - now;
	struct timespec req;
	req.tv_sec = (time_t)(diff / 1000000000LL);
	req.tv_nsec = (long)(diff % 1000000000LL);
	while (nanosleep(&req, &req) == -1 && errno == EINTR) {
		if (g_stop)
			break;
	}
}

enum {
	SHADER_NONE = 0,
	SHADER_LCD3X = 1,
	SHADER_GRID = 2,
	SHADER_SCANLINES = 3,
};

typedef struct {
	int mode_gba_bios;
	int fast_resume_only;
	int volume_fixed;
	int fixed_volume;
	int shader;
} BootIntroConf;

static void read_conf(BootIntroConf *cfg) {
	cfg->mode_gba_bios = 0;
	cfg->fast_resume_only = 0;
	cfg->volume_fixed = 0;
	cfg->fixed_volume = 50;
	cfg->shader = SHADER_NONE;

	FILE *fp = fopen(g_conf_path, "r");
	if (!fp)
		return;
	char line[256];
	while (fgets(line, sizeof(line), fp)) {
		trim_inplace(line);
		if (!line[0] || line[0] == '#')
			continue;
		char *eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq = '\0';
		char *k = line;
		char *v = eq + 1;
		trim_inplace(k);
		trim_inplace(v);
		if (strcmp(k, "mode") == 0) {
			cfg->mode_gba_bios = (strcmp(v, "gba_bios") == 0);
		} else if (strcmp(k, "volume_mode") == 0) {
			cfg->volume_fixed = (strcmp(v, "fixed") == 0);
		} else if (strcmp(k, "fast_resume_only") == 0) {
			cfg->fast_resume_only = (strcmp(v, "1") == 0 || strcmp(v, "true") == 0);
		} else if (strcmp(k, "volume") == 0) {
			cfg->fixed_volume = clampi(atoi(v), 0, 100);
		} else if (strcmp(k, "shader") == 0) {
			if (strcmp(v, "lcd3x") == 0) cfg->shader = SHADER_LCD3X;
			else if (strcmp(v, "grid") == 0) cfg->shader = SHADER_GRID;
			else if (strcmp(v, "scanlines") == 0) cfg->shader = SHADER_SCANLINES;
			else cfg->shader = SHADER_NONE;
		}
	}
	fclose(fp);
}

typedef struct {
	int sys_volume;
	int sys_muted;
	int fast_resume;
} SlotState;

static void lower_copy(char *dst, size_t dst_sz, const char *src) {
	size_t i = 0;
	for (; src[i] && i + 1 < dst_sz; i++)
		dst[i] = (char)tolower((unsigned char)src[i]);
	dst[i] = '\0';
}

static void read_slot_state(SlotState *st) {
	st->sys_volume = 60;
	st->sys_muted = 0;
	st->fast_resume = 0;

	FILE *fp = fopen(g_state_path, "r");
	if (!fp)
		return;
	char cart[256] = {0};
	char platform[64] = {0};
	int resume_default = 1;
	char per_plat_keys[16][64];
	int per_plat_vals[16];
	int per_plat_count = 0;

	char line[512];
	while (fgets(line, sizeof(line), fp)) {
		trim_inplace(line);
		if (!line[0] || line[0] == '#')
			continue;
		char *eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq = '\0';
		char *k = line;
		char *v = eq + 1;
		trim_inplace(k);
		trim_inplace(v);
		if (strcmp(k, "volume") == 0) {
			st->sys_volume = clampi(atoi(v), 0, 100);
		} else if (strcmp(k, "muted") == 0) {
			st->sys_muted = (atoi(v) != 0);
		} else if (strcmp(k, "cart") == 0) {
			snprintf(cart, sizeof(cart), "%s", v);
		} else if (strcmp(k, "cart_platform") == 0) {
			snprintf(platform, sizeof(platform), "%s", v);
		} else if (strcmp(k, "resume_load_default") == 0) {
			resume_default = (atoi(v) != 0);
		} else if (strncmp(k, "resume_load_", 12) == 0 && per_plat_count < 16) {
			lower_copy(per_plat_keys[per_plat_count], sizeof(per_plat_keys[0]), k + 12);
			per_plat_vals[per_plat_count] = (atoi(v) != 0);
			per_plat_count++;
		}
	}
	fclose(fp);

	if (cart[0] && platform[0]) {
		char p_lo[64];
		lower_copy(p_lo, sizeof(p_lo), platform);
		int enabled = resume_default;
		for (int i = 0; i < per_plat_count; i++) {
			if (strcmp(per_plat_keys[i], p_lo) == 0) {
				enabled = per_plat_vals[i];
				break;
			}
		}
		st->fast_resume = enabled;
	}
}

static uint8_t *read_whole_file(const char *path, size_t max_bytes, size_t *out_len) {
	FILE *fp = fopen(path, "rb");
	if (!fp)
		return NULL;
	if (fseek(fp, 0, SEEK_END) != 0) {
		fclose(fp);
		return NULL;
	}
	long sz = ftell(fp);
	if (sz <= 0 || (size_t)sz > max_bytes) {
		fclose(fp);
		return NULL;
	}
	if (fseek(fp, 0, SEEK_SET) != 0) {
		fclose(fp);
		return NULL;
	}
	uint8_t *buf = malloc((size_t)sz);
	if (!buf) {
		fclose(fp);
		return NULL;
	}
	size_t got = fread(buf, 1, (size_t)sz, fp);
	fclose(fp);
	if (got != (size_t)sz) {
		free(buf);
		return NULL;
	}
	*out_len = (size_t)sz;
	return buf;
}

static int prepare_scaled_wav(int eff_vol) {
	if (eff_vol <= 0)
		return 0;
	size_t len = 0;
	uint8_t *wav = read_whole_file(g_wav_path, MAX_WAV_BYTES, &len);
	if (!wav)
		return 0;
	if (len < 44 || memcmp(wav, "RIFF", 4) != 0 || memcmp(wav + 8, "WAVE", 4) != 0) {
		free(wav);
		return 0;
	}

	int fmt_ok = 0;
	size_t data_off = 0, data_len = 0;
	size_t pos = 12;
	while (pos + 8 <= len) {
		uint32_t csz = read_u32_le(wav + pos + 4);
		if (pos + 8 + csz > len)
			break;
		if (memcmp(wav + pos, "fmt ", 4) == 0 && csz >= 16) {
			uint16_t audio_fmt = read_u16_le(wav + pos + 8);
			uint16_t bps = read_u16_le(wav + pos + 22);
			if (audio_fmt == 1 && bps == 16)
				fmt_ok = 1;
		} else if (memcmp(wav + pos, "data", 4) == 0) {
			data_off = pos + 8;
			data_len = csz;
			break;
		}
		pos += 8 + csz + (csz & 1u);
	}
	if (!fmt_ok || data_off == 0 || data_len < 2 || data_off + data_len > len) {
		free(wav);
		return 0;
	}

	// Perceptual gain curve (~(vol/100)^1.6) in Q15 fixed point, avoiding -lm.
	uint32_t v = (uint32_t)clampi(eff_vol, 0, 100);
	uint32_t gain_q15 = ((v * v + 50u * v) * 32768u) / 15000u;
	if (gain_q15 > 32768u)
		gain_q15 = 32768u;

	if (gain_q15 < 32768u) {
		size_t samples = data_len / 2;
		uint8_t *p = wav + data_off;
		for (size_t i = 0; i < samples; i++) {
			int16_t s = (int16_t)read_u16_le(p);
			int32_t scaled = ((int32_t)s * (int32_t)gain_q15) >> 15;
			if (scaled > 32767) scaled = 32767;
			if (scaled < -32768) scaled = -32768;
			uint16_t u = (uint16_t)(int16_t)scaled;
			p[0] = (uint8_t)(u & 0xffu);
			p[1] = (uint8_t)((u >> 8) & 0xffu);
			p += 2;
		}
	}

	FILE *out = fopen(SCALED_g_wav_path, "wb");
	if (!out) {
		free(wav);
		return 0;
	}
	size_t written = fwrite(wav, 1, len, out);
	fclose(out);
	free(wav);
	if (written != len) {
		unlink(SCALED_g_wav_path);
		return 0;
	}
	return 1;
}

static void init_alsa_mixer(void) {
	// Match overlay/usr/sbin/baseos-startup-sound so the H700 speaker path is unmuted.
	int rc = system(
		"amixer -q -c 0 sset 'digital volume' 63 >/dev/null 2>&1 || true; "
		"amixer -q -c 0 sset 'lineout volume' 31 >/dev/null 2>&1 || true; "
		"amixer -q -c 0 sset 'OutputL Mixer DACL' on >/dev/null 2>&1 || true; "
		"amixer -q -c 0 sset 'OutputR Mixer DACR' on >/dev/null 2>&1 || true; "
		"amixer -q -c 0 sset 'LINEOUT' on >/dev/null 2>&1 || true; "
		"amixer -q -c 0 sset 'SPK' on >/dev/null 2>&1 || true"
	);
	(void)rc;
}

static pid_t spawn_aplay(const char *wav_path) {
	pid_t pid = fork();
	if (pid == 0) {
		int devnull = open("/dev/null", O_RDWR);
		if (devnull >= 0) {
			dup2(devnull, STDIN_FILENO);
			dup2(devnull, STDOUT_FILENO);
			dup2(devnull, STDERR_FILENO);
			if (devnull > STDERR_FILENO)
				close(devnull);
		}
		execlp("aplay", "aplay", "-q", "-D", "default", wav_path, (char *)NULL);
		_exit(127);
	}
	return pid;
}

static int normalise_rotation(int rot) {
	rot %= 360;
	if (rot < 0)
		rot += 360;
	return (rot == 90 || rot == 180 || rot == 270) ? rot : 0;
}

static int panel_rotation(void) {
	static const char key[] = "BASEOS_PANEL_ROTATION_CCW=";
	FILE *fp = fopen("/etc/baseos-release", "r");
	if (!fp)
		return 0;
	char line[160];
	int rot = 0;
	while (fgets(line, sizeof(line), fp)) {
		if (strncmp(line, key, sizeof(key) - 1) == 0) {
			rot = atoi(line + sizeof(key) - 1);
			break;
		}
	}
	fclose(fp);
	return normalise_rotation(rot);
}

static uint32_t make_pixel(const struct fb_var_screeninfo *v, uint8_t r, uint8_t g, uint8_t b) {
	uint32_t px = 0;
	if (v->red.length)
		px |= ((uint32_t)(r >> (8 - v->red.length))) << v->red.offset;
	if (v->green.length)
		px |= ((uint32_t)(g >> (8 - v->green.length))) << v->green.offset;
	if (v->blue.length)
		px |= ((uint32_t)(b >> (8 - v->blue.length))) << v->blue.offset;
	if (v->transp.length)
		px |= ((1u << v->transp.length) - 1u) << v->transp.offset;
	return px;
}

static void build_rgb565_lut_scaled(
	uint32_t *lut,
	const struct fb_var_screeninfo *v,
	uint32_t sr_scale,
	uint32_t sg_scale,
	uint32_t sb_scale
) {
	for (uint32_t c = 0; c < 65536u; c++) {
		uint32_t r5 = (c >> 11) & 31u;
		uint32_t g6 = (c >> 5) & 63u;
		uint32_t b5 = c & 31u;
		uint32_t r = (((r5 << 3) | (r5 >> 2)) * sr_scale + 128u) >> 8;
		uint32_t g = (((g6 << 2) | (g6 >> 4)) * sg_scale + 128u) >> 8;
		uint32_t b = (((b5 << 3) | (b5 >> 2)) * sb_scale + 128u) >> 8;
		if (r > 255u) r = 255u;
		if (g > 255u) g = 255u;
		if (b > 255u) b = 255u;
		lut[c] = make_pixel(v, (uint8_t)r, (uint8_t)g, (uint8_t)b);
	}
}

typedef struct {
	const uint32_t *lut[4];
	uint32_t scale[4];
	const uint8_t *x_edge;
	const uint8_t *y_edge;
	int shader;
	int cell;
} ShaderLuts;

static inline int shader_slot(const ShaderLuts *sl, int x, int y) {
	if (sl->shader == SHADER_NONE)
		return 0;
	int ye = sl->y_edge ? (int)sl->y_edge[y] : 0;
	if (sl->shader == SHADER_SCANLINES)
		return ye;
	int xe = sl->x_edge ? (int)sl->x_edge[x] : 0;
	return ye | (xe << 1);
}

static inline uint32_t blend_rgb565_mask(
	const struct fb_var_screeninfo *v,
	uint16_t c,
	const uint8_t *m,
	const uint32_t *lut565,
	uint32_t shade_scale
) {
	uint8_t inv_a = m[3];
	if (inv_a == 255u)
		return lut565[c];
	if (inv_a == 0u)
		return make_pixel(v, m[0], m[1], m[2]);
	uint32_t r5 = (c >> 11) & 31u;
	uint32_t g6 = (c >> 5) & 63u;
	uint32_t b5 = c & 31u;
	uint32_t sr = (((r5 << 3) | (r5 >> 2)) * shade_scale + 128u) >> 8;
	uint32_t sg = (((g6 << 2) | (g6 >> 4)) * shade_scale + 128u) >> 8;
	uint32_t sb = (((b5 << 3) | (b5 >> 2)) * shade_scale + 128u) >> 8;
	uint32_t r = (uint32_t)m[0] + ((sr * inv_a + 128u) >> 8);
	uint32_t g = (uint32_t)m[1] + ((sg * inv_a + 128u) >> 8);
	uint32_t b = (uint32_t)m[2] + ((sb * inv_a + 128u) >> 8);
	if (r > 255u) r = 255u;
	if (g > 255u) g = 255u;
	if (b > 255u) b = 255u;
	return make_pixel(v, (uint8_t)r, (uint8_t)g, (uint8_t)b);
}

static void rotate_point(int rot, int lw, int lh, int lx, int ly, int *px, int *py) {
	switch (rot) {
		case 90:  *px = ly;          *py = lw - 1 - lx; break;
		case 180: *px = lw - 1 - lx; *py = lh - 1 - ly; break;
		case 270: *px = lh - 1 - ly; *py = lx;          break;
		default:  *px = lx;          *py = ly;          break;
	}
}

static int decode_rle_frame(const uint8_t *src, size_t src_len, uint16_t *dst, size_t total_px) {
	size_t sp = 0;
	size_t dp = 0;
	while (sp < src_len && dp < total_px) {
		uint8_t ctrl = src[sp++];
		if (ctrl & 0x80u) {
			size_t run = (size_t)(ctrl & 0x7Fu) + 1u;
			if (sp + 2 > src_len)
				return 0;
			uint16_t px = read_u16_le(src + sp);
			sp += 2;
			if (dp + run > total_px)
				run = total_px - dp;
			for (size_t k = 0; k < run; k++)
				dst[dp++] = px;
		} else {
			size_t lit = (size_t)ctrl + 1u;
			if (sp + lit * 2u > src_len)
				return 0;
			if (dp + lit > total_px)
				lit = total_px - dp;
			for (size_t k = 0; k < lit; k++) {
				dst[dp++] = read_u16_le(src + sp);
				sp += 2;
			}
		}
	}
	return dp == total_px;
}

static void paint_mask_background(
	uint8_t *fb,
	const struct fb_var_screeninfo *v,
	const struct fb_fix_screeninfo *f,
	int rot,
	int lw,
	int lh,
	const uint8_t *mask
) {
	if (!mask)
		return;
	int bpp = (int)v->bits_per_pixel;
	int bytes = bpp / 8;
	for (int ly = 0; ly < lh; ly++) {
		const uint8_t *mrow = mask + (size_t)ly * (size_t)lw * 4u;
		for (int lx = 0; lx < lw; lx++) {
			const uint8_t *m = mrow + (size_t)lx * 4u;
			if (m[3] == 255u)
				continue;
			int px_i, py_i;
			rotate_point(rot, lw, lh, lx, ly, &px_i, &py_i);
			if (px_i < 0 || py_i < 0 || px_i >= (int)v->xres || py_i >= (int)v->yres)
				continue;
			uint32_t px = make_pixel(v, m[0], m[1], m[2]);
			uint8_t *d = fb + (size_t)py_i * f->line_length + (size_t)px_i * (size_t)bytes;
			if (bpp == 32) *(uint32_t *)d = px;
			else if (bpp == 16) *(uint16_t *)d = (uint16_t)px;
			else { d[0] = px & 0xffu; d[1] = (px >> 8) & 0xffu; d[2] = (px >> 16) & 0xffu; }
		}
	}
}

static void blit_frame(
	uint8_t *fb,
	const struct fb_var_screeninfo *v,
	const struct fb_fix_screeninfo *f,
	int rot,
	int lw,
	int lh,
	int dst_x,
	int dst_y,
	int dst_w,
	int dst_h,
	const uint16_t *src,
	int src_w,
	const int *sx_lut,
	const int *sy_lut,
	const ShaderLuts *sl,
	const uint8_t *mask,
	const uint8_t *row_has_mask,
	uint32_t *row_buf
) {
	int bpp = (int)v->bits_per_pixel;
	int bytes = bpp / 8;

	if (rot == 0) {
		int prev_sy = -1;
		int prev_ye = -1;
		int prev_valid = 0;
		const uint8_t *x_edge = sl->x_edge;
		const uint8_t *y_edge = sl->y_edge;
		const int has_x_shader = (sl->shader == SHADER_LCD3X || sl->shader == SHADER_GRID);

		for (int y = 0; y < dst_h; y++) {
			int sy = sy_lut[y];
			const uint16_t *srow = src + (size_t)sy * (size_t)src_w;
			uint8_t *drow = fb + (size_t)(dst_y + y) * f->line_length + (size_t)dst_x * (size_t)bytes;
			int masked_row = (mask != NULL && (!row_has_mask || row_has_mask[y]));
			const uint8_t *mrow = masked_row ? (mask + ((size_t)(dst_y + y) * (size_t)lw + (size_t)dst_x) * 4u) : NULL;

			if (bpp == 32 && row_buf != NULL) {
				int ye = (sl->shader != SHADER_NONE && y_edge) ? (int)y_edge[y] : 0;
				const uint32_t *lut_a = sl->lut[ye];
				const uint32_t *lut_b = has_x_shader ? sl->lut[ye | 2] : lut_a;

				if (!mrow) {
					if (prev_valid && sy == prev_sy && ye == prev_ye) {
						memcpy(drow, row_buf, (size_t)dst_w * 4u);
						continue;
					}
					if (!has_x_shader) {
						for (int x = 0; x < dst_w; x++)
							row_buf[x] = lut_a[srow[sx_lut[x]]];
					} else {
						for (int x = 0; x < dst_w; x++) {
							const uint32_t *lut = x_edge[x] ? lut_b : lut_a;
							row_buf[x] = lut[srow[sx_lut[x]]];
						}
					}
					memcpy(drow, row_buf, (size_t)dst_w * 4u);
					prev_sy = sy;
					prev_ye = ye;
					prev_valid = 1;
				} else {
					uint32_t scale_a = sl->scale[ye];
					uint32_t scale_b = has_x_shader ? sl->scale[ye | 2] : scale_a;
					for (int x = 0; x < dst_w; x++) {
						const uint8_t *m = mrow + (size_t)x * 4u;
						uint8_t inv_a = m[3];
						if (inv_a == 255u) {
							const uint32_t *lut = (has_x_shader && x_edge[x]) ? lut_b : lut_a;
							row_buf[x] = lut[srow[sx_lut[x]]];
						} else if (inv_a == 0u) {
							row_buf[x] = make_pixel(v, m[0], m[1], m[2]);
						} else {
							int xe = (has_x_shader && x_edge[x]) ? 1 : 0;
							row_buf[x] = blend_rgb565_mask(v, srow[sx_lut[x]], m,
							                               xe ? lut_b : lut_a,
							                               xe ? scale_b : scale_a);
						}
					}
					memcpy(drow, row_buf, (size_t)dst_w * 4u);
					prev_valid = 0;
				}
			} else if (bpp == 32) {
				uint32_t *d32 = (uint32_t *)drow;
				if (!mrow && sl->shader == SHADER_NONE) {
					const uint32_t *lut0 = sl->lut[0];
					for (int x = 0; x < dst_w; x++)
						d32[x] = lut0[srow[sx_lut[x]]];
				} else if (!mrow) {
					for (int x = 0; x < dst_w; x++) {
						int sidx = shader_slot(sl, x, y);
						d32[x] = sl->lut[sidx][srow[sx_lut[x]]];
					}
				} else {
					for (int x = 0; x < dst_w; x++) {
						int sidx = shader_slot(sl, x, y);
						d32[x] = blend_rgb565_mask(v, srow[sx_lut[x]], mrow + (size_t)x * 4u, sl->lut[sidx], sl->scale[sidx]);
					}
				}
			} else if (bpp == 16) {
				uint16_t *d16 = (uint16_t *)drow;
				if (!mrow) {
					for (int x = 0; x < dst_w; x++) {
						int sidx = shader_slot(sl, x, y);
						d16[x] = (uint16_t)sl->lut[sidx][srow[sx_lut[x]]];
					}
				} else {
					for (int x = 0; x < dst_w; x++) {
						int sidx = shader_slot(sl, x, y);
						d16[x] = (uint16_t)blend_rgb565_mask(v, srow[sx_lut[x]], mrow + (size_t)x * 4u, sl->lut[sidx], sl->scale[sidx]);
					}
				}
			} else {
				for (int x = 0; x < dst_w; x++) {
					int sidx = shader_slot(sl, x, y);
					uint32_t px = mrow
						? blend_rgb565_mask(v, srow[sx_lut[x]], mrow + (size_t)x * 4u, sl->lut[sidx], sl->scale[sidx])
						: sl->lut[sidx][srow[sx_lut[x]]];
					drow[x * 3 + 0] = (uint8_t)(px & 0xffu);
					drow[x * 3 + 1] = (uint8_t)((px >> 8) & 0xffu);
					drow[x * 3 + 2] = (uint8_t)((px >> 16) & 0xffu);
				}
			}
		}
		return;
	}

	for (int y = 0; y < dst_h; y++) {
		const uint16_t *srow = src + (size_t)sy_lut[y] * (size_t)src_w;
		int ly = dst_y + y;
		const uint8_t *mrow = mask ? (mask + ((size_t)ly * (size_t)lw + (size_t)dst_x) * 4u) : NULL;
		for (int x = 0; x < dst_w; x++) {
			int px_i, py_i;
			rotate_point(rot, lw, lh, dst_x + x, ly, &px_i, &py_i);
			if (px_i < 0 || py_i < 0 || px_i >= (int)v->xres || py_i >= (int)v->yres)
				continue;
			int sidx = shader_slot(sl, x, y);
			uint32_t px = mrow
				? blend_rgb565_mask(v, srow[sx_lut[x]], mrow + (size_t)x * 4u, sl->lut[sidx], sl->scale[sidx])
				: sl->lut[sidx][srow[sx_lut[x]]];
			uint8_t *d = fb + (size_t)py_i * f->line_length + (size_t)px_i * (size_t)bytes;
			if (bpp == 32) {
				*(uint32_t *)d = px;
			} else if (bpp == 16) {
				*(uint16_t *)d = (uint16_t)px;
			} else {
				d[0] = (uint8_t)(px & 0xffu);
				d[1] = (uint8_t)((px >> 8) & 0xffu);
				d[2] = (uint8_t)((px >> 16) & 0xffu);
			}
		}
	}
}

int main(int argc, char **argv) {
	if (argc > 1 && strcmp(argv[1], "--wake-only") == 0) {
		wake_display_and_led(0);
		return 0;
	}
	signal(SIGTERM, on_signal);
	unlink(VIDEO_DONE_PATH);
	resolve_paths(argc > 1 ? argv[1] : NULL);
	signal(SIGINT, on_signal);
	// Raise scheduling priority during boot so early frontend startup does not
	// preempt frame blitting across a VSync boundary.
	(void)setpriority(PRIO_PROCESS, 0, -10);

	int fd = -1;
	uint8_t *fb = MAP_FAILED;
	size_t map_len = 0;
	uint8_t *anim = NULL;
	uint8_t *mask_file = NULL;
	const uint8_t *mask_pixels = NULL;
	uint16_t *frame_buf = NULL;
	uint32_t *lut565 = NULL;
	uint32_t *lut565_row = NULL;
	uint32_t *lut565_col = NULL;
	uint32_t *lut565_corner = NULL;
	int *sx_lut = NULL;
	int *sy_lut = NULL;
	uint8_t *x_edge_lut = NULL;
	uint8_t *y_edge_lut = NULL;
	uint8_t *row_has_mask = NULL;
	uint32_t *row_buf = NULL;
	pid_t aplay_pid = -1;
	int has_wav = 0;

	BootIntroConf cfg;
	read_conf(&cfg);
	if (!cfg.mode_gba_bios)
		goto cleanup;

	SlotState st;
	read_slot_state(&st);
	if (cfg.fast_resume_only && !st.fast_resume)
		goto cleanup;

	size_t anim_len = 0;
	anim = read_whole_file(g_anim_path, MAX_ANIM_BYTES, &anim_len);
	if (!anim || anim_len < 20 || memcmp(anim, "SBAN", 4) != 0) {
		fprintf(stderr, "boot-anim: invalid or missing %s (len=%zu)\n", g_anim_path, anim_len);
		goto cleanup;
	}

	uint16_t version = read_u16_le(anim + 4);
	uint16_t src_w = read_u16_le(anim + 6);
	uint16_t src_h = read_u16_le(anim + 8);
	uint16_t fps_num = read_u16_le(anim + 10);
	uint16_t frame_count = read_u16_le(anim + 12);
	uint16_t audio_delay = read_u16_le(anim + 14);
	if (version != 1 || src_w == 0 || src_w > 480 || src_h == 0 || src_h > 320 || frame_count == 0 || frame_count > 600)
		goto cleanup;
	if (fps_num == 0 || fps_num > 120)
		fps_num = 60;

	int eff_vol = cfg.volume_fixed ? cfg.fixed_volume : (st.sys_muted ? 0 : st.sys_volume);
	has_wav = prepare_scaled_wav(eff_vol);
	if (has_wav)
		init_alsa_mixer();

	fd = open("/dev/fb0", O_RDWR);
	if (fd < 0)
		goto cleanup;

	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	if (ioctl(fd, FBIOGET_VSCREENINFO, &v) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &f) < 0)
		goto cleanup;
	if (v.bits_per_pixel != 16 && v.bits_per_pixel != 24 && v.bits_per_pixel != 32)
		goto cleanup;

	map_len = f.smem_len ? (size_t)f.smem_len : (size_t)f.line_length * (size_t)v.yres;
	fb = mmap(NULL, map_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (fb == MAP_FAILED)
		goto cleanup;

	int rot = panel_rotation();
	int lw = (rot == 90 || rot == 270) ? (int)v.yres : (int)v.xres;
	int lh = (rot == 90 || rot == 270) ? (int)v.xres : (int)v.yres;
	if (lw <= 0 || lh <= 0)
		goto cleanup;

	// Aspect-preserving fit inside (lw, lh): exact 3x (720x480) on RG34XX,
	// letterboxed cleanly on 4:3 (640x426) or 1:1 (720x480).
	int dst_w, dst_h;
	if ((int64_t)lw * src_h <= (int64_t)lh * src_w) {
		dst_w = lw;
		dst_h = (int)(((int64_t)lw * src_h) / src_w);
	} else {
		dst_h = lh;
		dst_w = (int)(((int64_t)lh * src_w) / src_h);
	}
	if (dst_w <= 0) dst_w = 1;
	if (dst_h <= 0) dst_h = 1;
	int dst_x = (lw - dst_w) / 2;
	int dst_y = (lh - dst_h) / 2;

	size_t total_px = (size_t)src_w * (size_t)src_h;
	frame_buf = malloc(total_px * sizeof(uint16_t));
	lut565 = malloc(65536u * sizeof(uint32_t));
	sx_lut = malloc((size_t)dst_w * sizeof(int));
	sy_lut = malloc((size_t)dst_h * sizeof(int));
	if (!frame_buf || !lut565 || !sx_lut || !sy_lut)
		goto cleanup;

	build_rgb565_lut_scaled(lut565, &v, 256u, 256u, 256u);
	ShaderLuts sl;
	sl.shader = cfg.shader;
	sl.cell = (src_w > 0 && dst_w / src_w >= 2) ? (dst_w / src_w) : 3;
	for (int k = 0; k < 4; k++) { sl.lut[k] = lut565; sl.scale[k] = 256u; }
	if (cfg.shader != SHADER_NONE) {
		uint32_t s_row = 200u, s_col = 256u, s_corner = 200u;
		if (cfg.shader == SHADER_LCD3X) { s_row = 198u; s_col = 216u; s_corner = 168u; }
		else if (cfg.shader == SHADER_GRID) { s_row = 192u; s_col = 192u; s_corner = 156u; }
		else if (cfg.shader == SHADER_SCANLINES) { s_row = 180u; s_col = 256u; s_corner = 180u; }
		lut565_row = malloc(65536u * sizeof(uint32_t));
		if (lut565_row) {
			build_rgb565_lut_scaled(lut565_row, &v, s_row, s_row, s_row);
			sl.lut[1] = lut565_row; sl.scale[1] = s_row;
		}
		if (s_col != 256u) {
			lut565_col = malloc(65536u * sizeof(uint32_t));
			lut565_corner = malloc(65536u * sizeof(uint32_t));
			if (lut565_col) {
				build_rgb565_lut_scaled(lut565_col, &v, s_col, s_col, s_col);
				sl.lut[2] = lut565_col; sl.scale[2] = s_col;
			}
			if (lut565_corner) {
				build_rgb565_lut_scaled(lut565_corner, &v, s_corner, s_corner, s_corner);
				sl.lut[3] = lut565_corner; sl.scale[3] = s_corner;
			}
		}
	}
	for (int x = 0; x < dst_w; x++)
		sx_lut[x] = (int)(((int64_t)x * src_w) / dst_w);
	for (int y = 0; y < dst_h; y++)
		sy_lut[y] = (int)(((int64_t)y * src_h) / dst_h);

	x_edge_lut = calloc((size_t)dst_w, 1u);
	y_edge_lut = calloc((size_t)dst_h, 1u);
	row_buf = malloc((size_t)dst_w * sizeof(uint32_t));
	if (x_edge_lut && y_edge_lut && sl.cell > 0) {
		for (int x = 0; x < dst_w; x++)
			x_edge_lut[x] = (uint8_t)((x % sl.cell) == (sl.cell - 1));
		for (int y = 0; y < dst_h; y++)
			y_edge_lut[y] = (uint8_t)((y % sl.cell) == (sl.cell - 1));
	}
	sl.x_edge = x_edge_lut;
	sl.y_edge = y_edge_lut;

	size_t mask_len = 0;
	mask_file = read_whole_file(g_mask_path, MAX_MASK_BYTES, &mask_len);
	if (mask_file && mask_len >= 12 && memcmp(mask_file, "SBMK", 4) == 0) {
		uint16_t mv = read_u16_le(mask_file + 4);
		uint16_t mw = read_u16_le(mask_file + 6);
		uint16_t mh = read_u16_le(mask_file + 8);
		size_t need = 12u + (size_t)mw * (size_t)mh * 4u;
		if (mv == 1 && (int)mw == lw && (int)mh == lh && mask_len >= need)
			mask_pixels = mask_file + 12;
	}
	if (mask_pixels) {
		row_has_mask = calloc((size_t)dst_h, 1u);
		if (row_has_mask) {
			for (int y = 0; y < dst_h; y++) {
				const uint8_t *mrow = mask_pixels + ((size_t)(dst_y + y) * (size_t)lw + (size_t)dst_x) * 4u;
				for (int x = 0; x < dst_w; x++) {
					if (mrow[(size_t)x * 4u + 3u] != 255u) {
						row_has_mask[y] = 1u;
						break;
					}
				}
			}
		}
	}

	fprintf(stderr, "boot-anim: start %ux%u %u frames @%ufps vol=%d wav=%d mask=%d shader=%d fb=%ux%u@%ubpp rot=%d\n",
	        src_w, src_h, frame_count, fps_num, eff_vol, has_wav, mask_pixels != NULL, cfg.shader,
	        v.xres, v.yres, v.bits_per_pixel, rot);

	// Use double-buffered page flipping when fbdev exposes 2+ vertical pages
	// (e.g. 720x960 on RG34XX) so every frame flips cleanly on VSync with zero tearing.
	size_t page_bytes = (size_t)f.line_length * (size_t)v.yres;
	int double_buf = (v.yres_virtual >= v.yres * 2u && map_len >= page_bytes * 2u);
	if (page_bytes > map_len)
		page_bytes = map_len;
	memset(fb, 0, page_bytes);
	paint_mask_background(fb, &v, &f, rot, lw, lh, mask_pixels);
	if (double_buf) {
		memset(fb + page_bytes, 0, page_bytes);
		paint_mask_background(fb + page_bytes, &v, &f, rot, lw, lh, mask_pixels);
	}
	ioctl(fd, FBIOBLANK, FB_BLANK_UNBLANK);
	wake_display_and_led(WAKE_PREROLL_MS);

	int back_page = double_buf ? 1 : 0;
	int64_t t0 = monotonic_ns();
	int64_t frame_ns = 1000000000LL / (int64_t)fps_num;
	int64_t deadline_ns = t0 + (int64_t)MAX_RUN_MS * 1000000LL;
	size_t pos = 20;
	uint32_t rendered = 0;
	uint32_t dropped = 0;

	for (uint16_t i = 0; i < frame_count && !g_stop; i++) {
		if (monotonic_ns() >= deadline_ns)
			break;
		if (pos + 4 > anim_len)
			break;
		uint32_t payload_len = read_u32_le(anim + pos);
		pos += 4;
		if (pos + payload_len > anim_len)
			break;
		if (!decode_rle_frame(anim + pos, payload_len, frame_buf, total_px))
			break;
		pos += payload_len;

		if (has_wav && aplay_pid < 0 && i >= audio_delay)
			aplay_pid = spawn_aplay(SCALED_g_wav_path);

		int64_t next_ns = t0 + (int64_t)(i + 1) * frame_ns;
		// Allow 1-frame tolerance for 59.94 Hz VSync jitter while still catching up
		// if a frame falls genuinely behind audio.
		if (i == 0 || i + 1 == frame_count || monotonic_ns() < next_ns + frame_ns) {
			uint8_t *dst_fb = fb + (size_t)back_page * page_bytes;
			if (!double_buf) {
				int zero = 0;
				ioctl(fd, FBIO_WAITFORVSYNC, &zero);
			}
			blit_frame(dst_fb, &v, &f, rot, lw, lh, dst_x, dst_y, dst_w, dst_h,
			           frame_buf, src_w, sx_lut, sy_lut, &sl, mask_pixels,
			           row_has_mask, row_buf);
			if (double_buf || i == 0) {
				v.xoffset = 0;
				v.yoffset = (uint32_t)back_page * v.yres;
				if (ioctl(fd, FBIOPAN_DISPLAY, &v) < 0 && i == 0) {
					v.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
					ioctl(fd, FBIOPUT_VSCREENINFO, &v);
				}
				if (double_buf)
					back_page ^= 1;
			}
			rendered++;
		} else {
			dropped++;
		}

		sleep_until_ns(next_ns);
	}

	fprintf(stderr, "boot-anim: video done in %lld ms (rendered=%u dropped=%u/%u)\n",
	        (long long)((monotonic_ns() - t0) / 1000000LL),
	        rendered, dropped, (unsigned)frame_count);
	// Signal frontend that framebuffer handoff is safe right away while aplay
	// finishes the natural chime decay tail (just like real GBA hardware).
	{
		int vfd = open(VIDEO_DONE_PATH, O_CREAT | O_WRONLY | O_TRUNC, 0644);
		if (vfd >= 0)
			close(vfd);
	}

	if (aplay_pid > 0) {
		while (!g_stop && monotonic_ns() < deadline_ns) {
			int status = 0;
			pid_t w = waitpid(aplay_pid, &status, WNOHANG);
			if (w == aplay_pid || w < 0) {
				aplay_pid = -1;
				break;
			}
			struct timespec ts = {0, 15000000L}; // 15 ms
			nanosleep(&ts, NULL);
		}
		if (aplay_pid > 0) {
			kill(aplay_pid, SIGTERM);
			waitpid(aplay_pid, NULL, 0);
			aplay_pid = -1;
		}
	}

cleanup:
	wake_display_and_led(0);
	if (aplay_pid > 0) {
		kill(aplay_pid, SIGTERM);
		waitpid(aplay_pid, NULL, 0);
	}
	free(row_buf);
	free(row_has_mask);
	free(y_edge_lut);
	free(x_edge_lut);
	free(sy_lut);
	free(sx_lut);
	free(lut565_corner);
	free(lut565_col);
	free(lut565_row);
	free(lut565);
	free(frame_buf);
	free(mask_file);
	free(anim);
	if (fb != MAP_FAILED)
		munmap(fb, map_len);
	if (fd >= 0)
		close(fd);
	if (has_wav)
		unlink(SCALED_g_wav_path);
	unlink(LOCK_PATH);
	return 0;
}
