// SPDX-License-Identifier: Apache-2.0
#define LV_USE_PRIVATE_API 1 // For the lv_obj_class_t declaration

#include <lvgl/widgets/list.h>
#include <lvgl/grid_navigation.h>

// Not static: the theme styles lists by these classes
extern "C" const lv_obj_class_t lvgl_list_class = {
    .base_class = &lv_obj_class,
    .constructor_cb = nullptr,
    .destructor_cb = nullptr,
    .event_cb = nullptr,
    .user_data = nullptr,
    .name = "list",
    .width_def = (LV_DPI_DEF * 3) / 2,
    .height_def = LV_DPI_DEF * 2,
    .editable = LV_OBJ_CLASS_EDITABLE_INHERIT,
    .group_def = LV_OBJ_CLASS_GROUP_DEF_INHERIT,
    .instance_size = 0,
    .theme_inheritable = LV_OBJ_CLASS_THEME_INHERITABLE_FALSE
};

extern "C" const lv_obj_class_t lvgl_list_text_class = {
    .base_class = &lv_label_class,
    .constructor_cb = nullptr,
    .destructor_cb = nullptr,
    .event_cb = nullptr,
    .user_data = nullptr,
    .name = "list_text",
    .width_def = LV_PCT(100),
    .height_def = LV_SIZE_CONTENT,
    .editable = LV_OBJ_CLASS_EDITABLE_INHERIT,
    .group_def = LV_OBJ_CLASS_GROUP_DEF_INHERIT,
    .instance_size = 0,
    .theme_inheritable = LV_OBJ_CLASS_THEME_INHERITABLE_FALSE
};

extern "C" const lv_obj_class_t lvgl_list_button_class = {
    .base_class = &lv_button_class,
    .constructor_cb = nullptr,
    .destructor_cb = nullptr,
    .event_cb = nullptr,
    .user_data = nullptr,
    .name = "list_button",
    .width_def = LV_PCT(100),
    .height_def = LV_SIZE_CONTENT,
    .editable = LV_OBJ_CLASS_EDITABLE_INHERIT,
    .group_def = LV_OBJ_CLASS_GROUP_DEF_INHERIT,
    .instance_size = 0,
    .theme_inheritable = LV_OBJ_CLASS_THEME_INHERITABLE_FALSE
};

static bool has_grid_navigation_ancestor(lv_obj_t* parent) {
    for (lv_obj_t* ancestor = parent; ancestor != nullptr; ancestor = lv_obj_get_parent(ancestor)) {
        if (lvgl_grid_navigation_is_container(ancestor)) {
            return true;
        }
    }
    return false;
}

lv_obj_t* lvgl_list_create(lv_obj_t* parent) {
    lv_obj_t* obj = lv_obj_class_create_obj(&lvgl_list_class, parent);
    lv_obj_class_init_obj(obj);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN);
    // A list is one stop in the surrounding focus group; its rows are navigated vertically.
    if (!has_grid_navigation_ancestor(parent)) {
        lvgl_grid_navigation_add(obj);
    }
    return obj;
}

lv_obj_t* lvgl_list_add_text(lv_obj_t* list, const char* text) {
    lv_obj_t* obj = lv_obj_class_create_obj(&lvgl_list_text_class, list);
    lv_obj_class_init_obj(obj);
    lv_label_set_text(obj, text);
    return obj;
}

lv_obj_t* lvgl_list_add_button(lv_obj_t* list, const void* icon, const char* text) {
    lv_obj_t* obj = lv_obj_class_create_obj(&lvgl_list_button_class, list);
    lv_obj_class_init_obj(obj);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW);

    if (icon != nullptr) {
        lv_obj_t* image = lv_image_create(obj);
        lv_image_set_src(image, icon);
    }

    if (text != nullptr) {
        lv_obj_t* label = lv_label_create(obj);
        lv_label_set_text(label, text);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
        lv_obj_set_flex_grow(label, 1);
    }

    return obj;
}

void lvgl_list_hide_last_divider(lv_obj_t* list) {
    const uint32_t count = lv_obj_get_child_count(list);
    if (count > 0) {
        lv_obj_set_style_border_width(lv_obj_get_child(list, static_cast<int32_t>(count) - 1), 0, LV_STATE_DEFAULT);
    }
}
