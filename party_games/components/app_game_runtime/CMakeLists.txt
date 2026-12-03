idf_component_register(
    SRCS
        "app_game_runtime.c"
        "home_view.c"
        "cam_rps_view.c"
        "cam_vision_native.cpp"
        "bottle_view.c"
        "rps_view.c"
        "dice_view.c"
        "kr_font.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private"
    REQUIRES examples_common
    PRIV_REQUIRES
        app_game
        raylib-lite-engine
        esp_video
        hand_detect
        hand_gesture_recognition
        esp_board_manager
        efuse
        esp_driver_cam
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_ppa
        esp_mm
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE RAYLIB_LITE_GAME_NATIVE=1)
