idf_component_register(
    SRCS
        "app_game_runtime.c"
        "agent_view.c"
        "kr_font.c"
        "kr_font_data.c"
        "qr_encode.c"
        "agent_store_native.c"
        "agent_net_native.c"
        "agent_portal_native.c"
        "agent_audio_native.c"
        "agent_cam_native.c"
        "agent_openai_native.c"
        "agent_pipeline_native.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private"
    REQUIRES examples_common
    PRIV_REQUIRES
        app_game
        raylib-lite-engine
        nvs_flash
        esp_wifi
        esp_netif
        esp_event
        esp_http_server
        esp_http_client
        mbedtls
        espressif__mdns
        esp_timer
        esp_driver_gpio
        esp_driver_i2s
        esp_driver_i2c
        esp_driver_cam
        esp_driver_jpeg
        esp_hw_support
        espressif__esp_board_manager
        espressif__esp_codec_dev
        espressif__esp_video
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE RAYLIB_LITE_GAME_NATIVE=1)
