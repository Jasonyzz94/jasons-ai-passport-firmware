# 工具箱固件。界面代码(app_*.c、shell、ui)与模拟器共用;esp_*.c 只在固件里编译。
file(GLOB TOOLBOX_SRCS
    "${CMAKE_CURRENT_LIST_DIR}/app_*.c"
    "${CMAKE_CURRENT_LIST_DIR}/esp_*.c")

idf_component_register(
    SRCS ${TOOLBOX_SRCS}
         "shell.c" "ui.c" "icons.c" "pixel_art.c" "settings.c"
         "pomodoro.c" "audio_dsp.c" "hid_keymap.c" "ble_sec.c" "link_proto.c" "weather_shape.c" "noise_gen.c" "ics_parse.c" "pet.c" "pet_art.c" "breath.c" "voice_cfg.c" "wifi_list.c"
         "tank_app.c" "tank_art.c" "tank_art_tables.c" "tank_sim.c" "tank_tap.c" "tank_text_lvgl.c"
    INCLUDE_DIRS "."
    REQUIRES bsp esp_lcd esp_timer nvs_flash esp_wifi esp_netif esp_event esp_http_client
             esp_http_server json lwip bt esp_hid mbedtls
)

# 鱼缸的渲染、世界与敲击检测每帧/每个采样都要跑,C3 没有 FPU,调试配置下也按 -O2 编。
set_source_files_properties(tank_art.c tank_sim.c tank_tap.c PROPERTIES COMPILE_OPTIONS "-O2")

# 生成的中文/数字字库(tools/gen_fonts.py)
file(GLOB TOOLBOX_FONTS "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/*.c")
target_sources(${COMPONENT_LIB} PRIVATE ${TOOLBOX_FONTS})

# LVGL 的内存函数由 esp_lv_mem.c 提供(只被 LVGL 引用,强制链接进来)。
foreach(sym lv_mem_init lv_mem_deinit lv_mem_add_pool lv_mem_remove_pool lv_malloc_core
            lv_realloc_core lv_free_core lv_mem_monitor_core lv_mem_test_core)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u ${sym}")
endforeach()
