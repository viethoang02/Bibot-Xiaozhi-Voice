idf_component_register(SRCS "main.c" "kws_engine.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_wifi esp_event esp_netif nvs_flash esp_http_client esp_http_server app_update driver esp_timer esp_lcd
                       EMBED_FILES
                           "sounds/ready.pcm"
                           "sounds/forward.pcm"
                           "sounds/backward.pcm"
                           "sounds/left.pcm"
                           "sounds/right.pcm"
                           "sounds/stop.pcm"
                           "sounds/shake.pcm"
                           "sounds/wake.pcm")
