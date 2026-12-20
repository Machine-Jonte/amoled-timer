idf_component_register(
    SRCS main.c app.c timekeeper.c gesture.c board.c beeper.c ui.c bean.c bean_mode.c bean_voice.c bean_voice_christmas.c mic.c
         fonts/font_light_96.c fonts/font_light_72.c fonts/font_light_56.c fonts/font_light_40.c fonts/font_regular_22.c
    INCLUDE_DIRS .
    REQUIRES esp_timer esp_pm nvs_flash driver esp_lcd)

idf_component_get_property(LVGL_LIB lvgl__lvgl COMPONENT_LIB)
target_compile_options(${LVGL_LIB} PRIVATE -DLV_LVGL_H_INCLUDE_SIMPLE -Wno-error=attributes)
