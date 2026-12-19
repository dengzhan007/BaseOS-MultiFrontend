#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "baseos-control-center-input.h"

int main(void)
{
    BaseOSInputState state;
    memset(&state, 0, sizeof(state));

    /* The RG34XX device tree assigns BTN_WEST/BTN_Z to L1/R1;
     * BTN_TL/BTN_TR are Select/Start and must not open the selector. */
    assert(baseos_is_boot_selector_key(BTN_WEST));
    assert(baseos_is_boot_selector_key(BTN_Z));
    assert(!baseos_is_boot_selector_key(BTN_TL));
    assert(!baseos_is_boot_selector_key(BTN_TR));

    /* Same device tree puts L2/R2 on BTN_SELECT/BTN_START and MENU on
     * BTN_TL2. UI actions answer to the printed button, so both codes of a
     * pair must be accepted and neither may leak into the other pair. */
    assert(baseos_is_select_key(BTN_TL));
    assert(baseos_is_select_key(BTN_SELECT));
    assert(!baseos_is_select_key(BTN_TR));
    assert(!baseos_is_select_key(BTN_START));
    assert(baseos_is_start_key(BTN_TR));
    assert(baseos_is_start_key(BTN_START));

    /* The button test needs a chord that users can actually press: SELECT +
     * START, not the old MENU + START. The caller resolves either code of a
     * pair, so the helper only sees two already-resolved flags. */
    assert(baseos_is_button_test_exit_chord(1, 1));
    assert(!baseos_is_button_test_exit_chord(1, 0));
    assert(!baseos_is_button_test_exit_chord(0, 1));
    assert(!baseos_is_button_test_exit_chord(0, 0));
    assert(!baseos_is_start_key(BTN_TL));
    assert(!baseos_is_start_key(BTN_SELECT));

    /* Selector hotkey token mapping: H700 layout maps printed buttons to
     * canonical baseos.conf tokens and rejects reserved MENU / non-GPIO keys. */
    assert(strcmp(baseos_key_to_selector_token(BTN_WEST, 1), "L1") == 0);
    assert(strcmp(baseos_key_to_selector_token(BTN_Z, 1), "R1") == 0);
    assert(strcmp(baseos_key_to_selector_token(BTN_SELECT, 1), "L2") == 0);
    assert(strcmp(baseos_key_to_selector_token(BTN_START, 1), "R2") == 0);
    assert(strcmp(baseos_key_to_selector_token(BTN_TL, 1), "SELECT") == 0);
    assert(strcmp(baseos_key_to_selector_token(BTN_TR, 1), "START") == 0);
    assert(strcmp(baseos_key_to_selector_token(BTN_SOUTH, 1), "A") == 0);
    assert(strcmp(baseos_key_to_selector_token(BTN_EAST, 1), "B") == 0);
    assert(strcmp(baseos_key_to_selector_token(BTN_NORTH, 1), "X") == 0);
    assert(strcmp(baseos_key_to_selector_token(BTN_C, 1), "Y") == 0);
    assert(strcmp(baseos_key_to_selector_token(KEY_UP, 1), "UP") == 0);
    assert(strcmp(baseos_key_to_selector_token(KEY_VOLUMEUP, 1), "VOL_UP") == 0);
    assert(strcmp(baseos_key_to_selector_token(KEY_VOLUMEDOWN, 1), "VOL_DOWN") == 0);
    assert(baseos_key_to_selector_token(BTN_TL2, 1) == NULL);
    assert(baseos_key_to_selector_token(BTN_MODE, 1) == NULL);
    assert(baseos_key_to_selector_token(BTN_THUMBL, 1) == NULL);

    assert(baseos_map_input_event(&state, EV_KEY, KEY_UP, 1) == KEY_UP);
    assert(baseos_map_input_event(&state, EV_KEY, BTN_DPAD_DOWN, 1) == KEY_DOWN);
    assert(baseos_map_input_event(&state, EV_KEY, KEY_LEFT, 2) == KEY_LEFT);
    assert(baseos_map_input_event(&state, EV_KEY, BTN_DPAD_RIGHT, 0) == -1);

    assert(baseos_map_input_event(&state, EV_ABS, ABS_HAT0Y, -1) == KEY_UP);
    assert(baseos_map_input_event(&state, EV_ABS, ABS_HAT0Y, -1) == -1);
    assert(baseos_map_input_event(&state, EV_ABS, ABS_HAT0Y, 0) == -1);
    assert(baseos_map_input_event(&state, EV_ABS, ABS_HAT0Y, 1) == KEY_DOWN);
    assert(baseos_map_input_event(&state, EV_ABS, ABS_HAT0X, -1) == KEY_LEFT);
    assert(baseos_map_input_event(&state, EV_ABS, ABS_HAT0X, 1) == KEY_RIGHT);

    /* Anbernic H700 L3/R3 map to BTN_TR2 (313) and BTN_MODE (316). */
    assert(baseos_is_l3_key(BTN_TR2, 1));
    assert(baseos_is_l3_key(BTN_THUMBL, 1));
    assert(!baseos_is_l3_key(BTN_TR2, 0));
    assert(baseos_is_r3_key(BTN_MODE, 1));
    assert(baseos_is_r3_key(BTN_THUMBR, 1));
    assert(!baseos_is_r3_key(BTN_MODE, 0));

    /* H700 shifted analog sticks (ABS_Z/ABS_RX = left, ABS_RY/ABS_RZ = right)
     * with deadzone + hysteresis filtering. */
    BaseOSInputState h700_sticks;
    memset(&h700_sticks, 0, sizeof(h700_sticks));
    baseos_init_stick_axis(&h700_sticks.axes[0], ABS_Z, -4096, 4096, 0);
    baseos_init_stick_axis(&h700_sticks.axes[1], ABS_RX, -4096, 4096, 0);
    baseos_init_stick_axis(&h700_sticks.axes[2], ABS_RY, -4096, 4096, 0);
    baseos_init_stick_axis(&h700_sticks.axes[3], ABS_RZ, -4096, 4096, 0);

    /* Idle jitter inside deadzone must be ignored. */
    assert(baseos_map_stick_event(&h700_sticks, ABS_Z, 0) == -1);
    assert(baseos_map_stick_event(&h700_sticks, ABS_Z, 714) == -1);
    assert(baseos_map_stick_event(&h700_sticks, ABS_Z, -714) == -1);
    /* Pushing past 35% deadzone triggers once; holding does not spam. */
    assert(baseos_map_stick_event(&h700_sticks, ABS_Z, 1560) == BASEOS_TEST_AXIS_LX);
    assert(baseos_map_stick_event(&h700_sticks, ABS_Z, 4096) == -1);
    /* Returning to center must not emit a spurious event. */
    assert(baseos_map_stick_event(&h700_sticks, ABS_Z, 100) == -1);
    /* Pushing opposite direction triggers again. */
    assert(baseos_map_stick_event(&h700_sticks, ABS_Z, -2018) == BASEOS_TEST_AXIS_LX);
    /* Other 3 H700 axes map to LY, RX, RY respectively. */
    assert(baseos_map_stick_event(&h700_sticks, ABS_RX, -2018) == BASEOS_TEST_AXIS_LY);
    assert(baseos_map_stick_event(&h700_sticks, ABS_RY, 1632) == BASEOS_TEST_AXIS_RX);
    assert(baseos_map_stick_event(&h700_sticks, ABS_RZ, 1605) == BASEOS_TEST_AXIS_RY);

    puts("control-center input mapping tests passed");
    return 0;
}
