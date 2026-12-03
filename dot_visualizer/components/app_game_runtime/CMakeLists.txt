idf_component_register(
    SRCS
        "app_game_runtime.c"
        "viz_view.c"
        "mic_capture_native.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private"
    REQUIRES examples_common
    PRIV_REQUIRES
        app_game
        raylib-lite-engine
        esp_board_manager
        esp_codec_dev
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_i2s
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE RAYLIB_LITE_GAME_NATIVE=1)
