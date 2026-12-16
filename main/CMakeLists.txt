idf_component_register(
    SRCS "main.c"
         "tank_app.c"
         "tank_art.c"
         "tank_sim.c"
         "tank_tap.c"
         "tank_text_lvgl.c"
    INCLUDE_DIRS "."
    REQUIRES bsp esp_lcd esp_timer nvs_flash
)

# The renderer, world and knock detector run every frame / every sample on a
# core without an FPU; build them optimised even in debug configurations.
set_source_files_properties(tank_art.c tank_sim.c tank_tap.c PROPERTIES COMPILE_OPTIONS "-O2")
