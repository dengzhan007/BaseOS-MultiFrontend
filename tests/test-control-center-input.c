#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "baseos-control-center-input.h"

int main(void)
{
    BaseOSInputState state = {0, 0};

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

    puts("control-center input mapping tests passed");
    return 0;
}
