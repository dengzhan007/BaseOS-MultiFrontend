#ifndef BASEOS_CONTROL_CENTER_INPUT_H
#define BASEOS_CONTROL_CENTER_INPUT_H

#include <linux/input.h>
#include <stddef.h>

#define BASEOS_TEST_AXIS_LX (KEY_MAX + 1)
#define BASEOS_TEST_AXIS_LY (KEY_MAX + 2)
#define BASEOS_TEST_AXIS_RX (KEY_MAX + 3)
#define BASEOS_TEST_AXIS_RY (KEY_MAX + 4)

typedef struct {
    int enabled;
    int code;
    int center;
    int enter_dz;
    int exit_dz;
    int dir;
} BaseOSStickAxis;

typedef struct {
    int hat_x;
    int hat_y;
    BaseOSStickAxis axes[4];
} BaseOSInputState;

/* RG34XX H700 DT maps the physical shoulder buttons to BTN_WEST (L1)
 * and BTN_Z (R1). BTN_TL/BTN_TR are Select/Start on this device. */
static inline int baseos_is_boot_selector_key(int code)
{
    return code == BTN_WEST || code == BTN_Z;
}

/* The same vendor device tree puts L2/R2 on BTN_SELECT/BTN_START and MENU on
 * BTN_TL2, so a UI that binds actions to BTN_START/BTN_SELECT ends up driven by
 * the shoulder triggers while the labelled Select/Start keys do nothing. Accept
 * both codes: the physical key the user is told to press works, and a pad that
 * follows the conventional mapping keeps working too. */
static inline int baseos_is_select_key(int code)
{
    return code == BTN_TL || code == BTN_SELECT;
}

/* The button test consumes both face buttons, so it needs a deliberate chord
 * to leave. SELECT + START is the pair every H700 model has in the same place;
 * MENU + START was the old chord and users could not press it reliably. */
static inline int baseos_is_button_test_exit_chord(int select_down, int start_down)
{
    return select_down && start_down;
}

static inline int baseos_is_start_key(int code)
{
    return code == BTN_TR || code == BTN_START;
}

/* Anbernic H700 ANBERNIC-keys maps L3 to BTN_TR2 (313) and R3 to BTN_MODE (316)
 * instead of BTN_THUMBL (317) / BTN_THUMBR (318). */
static inline int baseos_is_l3_key(int code, int h700_layout)
{
    return code == BTN_THUMBL || (h700_layout && code == BTN_TR2);
}

static inline int baseos_is_r3_key(int code, int h700_layout)
{
    return code == BTN_THUMBR || (h700_layout && code == BTN_MODE);
}

static inline void baseos_init_stick_axis(BaseOSStickAxis *ax,
                                          int code,
                                          int min_v,
                                          int max_v,
                                          int flat)
{
    int half_span;
    if (!ax) return;
    ax->enabled = 1;
    ax->code = code;
    ax->dir = 0;
    if (max_v > min_v) {
        half_span = (max_v - min_v) / 2;
        ax->center = min_v + half_span;
    } else {
        half_span = 4096;
        ax->center = 0;
    }
    ax->enter_dz = half_span * 35 / 100;
    if (flat > ax->enter_dz) ax->enter_dz = flat;
    if (ax->enter_dz < 1) ax->enter_dz = 1;
    ax->exit_dz = ax->enter_dz * 60 / 100;
}

static inline void baseos_reset_stick_state(BaseOSInputState *state)
{
    if (!state) return;
    for (int i = 0; i < 4; ++i)
        state->axes[i].dir = 0;
}

/* Map an EV_ABS stick event with deadzone + hysteresis. Returns
 * BASEOS_TEST_AXIS_{LX,LY,RX,RY} only when an axis crosses into an active
 * direction beyond enter_dz, suppressing idle jitter and return-to-center
 * noise. */
static inline int baseos_map_stick_event(BaseOSInputState *state,
                                         unsigned int code,
                                         int value)
{
    if (!state) return -1;
    for (int i = 0; i < 4; ++i) {
        BaseOSStickAxis *ax = &state->axes[i];
        int delta, mag, new_dir;
        if (!ax->enabled || ax->code != (int)code) continue;
        delta = value - ax->center;
        mag = delta < 0 ? -delta : delta;
        new_dir = ax->dir;
        if (mag >= ax->enter_dz)
            new_dir = delta < 0 ? -1 : 1;
        else if (mag <= ax->exit_dz)
            new_dir = 0;
        if (new_dir == ax->dir) return -1;
        ax->dir = new_dir;
        return new_dir == 0 ? -1 : (BASEOS_TEST_AXIS_LX + i);
    }
    return -1;
}

/* Map a normalized UI key code to the canonical selector_key token stored in
 * baseos.conf. Returns NULL for reserved keys (MENU, which is owned by
 * boot-menu-held for USB storage mode) or non-GPIO inputs (analog sticks). */
static inline const char *baseos_key_to_selector_token(int key, int h700_layout)
{
    if (key == BTN_TL2 || key == BTN_MODE) return NULL;
    if (h700_layout) {
        switch (key) {
        case BTN_WEST: return "L1";
        case BTN_Z: return "R1";
        case BTN_SELECT: return "L2";
        case BTN_START: return "R2";
        case BTN_TL: return "SELECT";
        case BTN_TR: return "START";
        case BTN_SOUTH: return "A";
        case BTN_EAST: return "B";
        case BTN_NORTH: return "X";
        case BTN_C: return "Y";
        case KEY_UP: case BTN_DPAD_UP: return "UP";
        case KEY_DOWN: case BTN_DPAD_DOWN: return "DOWN";
        case KEY_LEFT: case BTN_DPAD_LEFT: return "LEFT";
        case KEY_RIGHT: case BTN_DPAD_RIGHT: return "RIGHT";
        case KEY_VOLUMEUP: return "VOL_UP";
        case KEY_VOLUMEDOWN: return "VOL_DOWN";
        default: return NULL;
        }
    }
    switch (key) {
    case BTN_TL: return "L1";
    case BTN_TR: return "R1";
    case BTN_Z: return "R1";
    case BTN_TR2: return "R2";
    case BTN_SELECT: return "SELECT";
    case BTN_START: return "START";
    case BTN_SOUTH: return "A";
    case BTN_EAST: return "B";
    case BTN_WEST: return "X";
    case BTN_NORTH: return "Y";
    case KEY_UP: case BTN_DPAD_UP: return "UP";
    case KEY_DOWN: case BTN_DPAD_DOWN: return "DOWN";
    case KEY_LEFT: case BTN_DPAD_LEFT: return "LEFT";
    case KEY_RIGHT: case BTN_DPAD_RIGHT: return "RIGHT";
    case KEY_VOLUMEUP: return "VOL_UP";
    case KEY_VOLUMEDOWN: return "VOL_DOWN";
    default: return NULL;
    }
}

/*
 * Normalize controller navigation into Linux KEY_* codes. RG34XX firmware
 * may expose the D-pad as EV_KEY, BTN_DPAD_* or as EV_ABS ABS_HAT0X/Y.
 */
static inline int baseos_map_input_event(BaseOSInputState *state,
                                         unsigned int type,
                                         unsigned int code,
                                         int value)
{
    if (type == EV_KEY) {
        if (value != 1 && value != 2) return -1;
        switch (code) {
        case KEY_UP:
        case BTN_DPAD_UP: return KEY_UP;
        case KEY_DOWN:
        case BTN_DPAD_DOWN: return KEY_DOWN;
        case KEY_LEFT:
        case BTN_DPAD_LEFT: return KEY_LEFT;
        case KEY_RIGHT:
        case BTN_DPAD_RIGHT: return KEY_RIGHT;
        default: return (int)code;
        }
    }

    if (type == EV_ABS && state) {
        if (code == ABS_HAT0X) {
            int previous = state->hat_x;
            state->hat_x = value;
            if (value == 0 || value == previous) return -1;
            return value < 0 ? KEY_LEFT : KEY_RIGHT;
        }
        if (code == ABS_HAT0Y) {
            int previous = state->hat_y;
            state->hat_y = value;
            if (value == 0 || value == previous) return -1;
            return value < 0 ? KEY_UP : KEY_DOWN;
        }
    }
    return -1;
}

#endif
