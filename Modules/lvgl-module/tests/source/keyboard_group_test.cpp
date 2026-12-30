#include "doctest.h"

#include <lvgl.h>
#include <lvgl/devices/keyboard.h>
#include <lvgl/devices/keyboard_private.h>
#include <tactility/drivers/keyboard.h>

// The tests run on one thread, without the LVGL task
int lvgl_lock_depth = 0;
extern "C" void lvgl_lock() { lvgl_lock_depth++; }
extern "C" void lvgl_unlock() { lvgl_lock_depth--; }

namespace {

struct FakeKeypad {
    bool pressed;
    uint32_t key;
};

FakeKeypad keypad {};
int clicks = 0;

void fakeRead(lv_indev_t*, lv_indev_data_t* data) {
    data->key = keypad.key;
    data->state = keypad.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void onClicked(lv_event_t*) {
    clicks++;
}

struct Fixture {
    lv_indev_t* indev = nullptr;
    lv_group_t* dialogGroup = nullptr;
    lv_obj_t* tile = nullptr;
    lv_obj_t* dialogButton = nullptr;

    Fixture() {
        keypad = {};
        clicks = 0;
        lv_init();
        lv_display_create(320, 240);
        lvgl_keyboard_on_start_lvgl();

        indev = lv_indev_create();
        lv_indev_set_type(indev, LV_INDEV_TYPE_KEYPAD);
        lv_indev_set_read_cb(indev, fakeRead);
        lv_indev_set_group(indev, lvgl_keyboard_get_app_group());

        tile = lv_button_create(lv_screen_active());
        lv_group_add_obj(lvgl_keyboard_get_app_group(), tile);

        dialogGroup = lv_group_create();
        dialogButton = lv_button_create(lv_screen_active());
        lv_group_add_obj(dialogGroup, dialogButton);
        lv_obj_add_event_cb(dialogButton, onClicked, LV_EVENT_CLICKED, nullptr);
    }

    ~Fixture() {
        lvgl_keyboard_set_active_group(nullptr);
        lv_group_delete(dialogGroup);
        lv_indev_delete(indev);
        lvgl_keyboard_on_stop_lvgl();
        lv_deinit();
    }
};

} // namespace

TEST_CASE_FIXTURE(Fixture, "Switching the keyboard group while a key is held releases the pressed widget") {
    keypad = { .pressed = true, .key = LV_KEY_ENTER };
    lv_indev_read(indev);
    REQUIRE(lv_obj_has_state(tile, LV_STATE_PRESSED));

    lvgl_keyboard_set_active_group(dialogGroup);
    CHECK_FALSE(lv_obj_has_state(tile, LV_STATE_PRESSED));

    // The held key neither presses nor clicks a widget of the new group
    lv_indev_read(indev);
    CHECK_FALSE(lv_obj_has_state(dialogButton, LV_STATE_PRESSED));
    keypad.pressed = false;
    lv_indev_read(indev);
    CHECK_EQ(clicks, 0);

    // The next key press works
    keypad.pressed = true;
    lv_indev_read(indev);
    keypad.pressed = false;
    lv_indev_read(indev);
    CHECK_EQ(clicks, 1);
}


TEST_CASE_FIXTURE(Fixture, "Software keyboard takes keypad focus and enters edit mode") {
    LvglSoftwareKeyboard softwareKeyboard {};
    lvgl_software_keyboard_construct(&softwareKeyboard, lv_screen_active());
    lv_obj_t* textarea = lv_textarea_create(lv_screen_active());
    lvgl_keyboard_add_textarea(&softwareKeyboard, textarea);

    lv_group_t* group = lvgl_keyboard_get_app_group();
    lv_group_focus_obj(textarea);
    lvgl_software_keyboard_show(&softwareKeyboard, textarea);

    CHECK_EQ(lv_group_get_focused(group), softwareKeyboard.object);
    CHECK(lv_group_get_editing(group));

    lvgl_software_keyboard_hide(&softwareKeyboard);
    CHECK(lv_obj_is_hidden(softwareKeyboard.object));
    CHECK_FALSE(lv_group_get_editing(group));
    CHECK_EQ(lv_group_get_focused(group), textarea);
    lvgl_software_keyboard_destruct(&softwareKeyboard);
}

TEST_CASE_FIXTURE(Fixture, "Vertical scroll consumes arrows until its edge, then leaves the scroll widget") {
    lv_group_t* group = lvgl_keyboard_get_app_group();
    lv_obj_t* scroll = lv_obj_create(lv_screen_active());
    lv_obj_set_size(scroll, 100, 60);
    lv_obj_set_scroll_dir(scroll, LV_DIR_VER);
    lv_obj_t* content = lv_obj_create(scroll);
    lv_obj_set_pos(content, 0, 0);
    lv_obj_set_size(content, 100, 220);
    lv_obj_update_layout(lv_screen_active());

    lv_group_add_obj(group, scroll);
    lv_group_focus_obj(scroll);

    KeyboardKeyData down { .key = CODEPOINT_ARROW_DOWN, .pressed = true };
    CHECK_EQ(lvgl_keyboard_translate_key(indev, &down), 0);
    CHECK(lv_obj_get_scroll_y(scroll) > 0);

    lv_obj_scroll_to_y(scroll, 1000, LV_ANIM_OFF);
    lv_obj_update_layout(scroll);
    CHECK_EQ(lvgl_keyboard_translate_key(indev, &down), 0);
    CHECK_NE(lv_group_get_focused(group), scroll);
}
