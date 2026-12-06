idf_component_register(SRCS "app_recorder.c" "note_net.c" "note_cloud.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES app_config app_store esp-mosaico-bsp esp_event esp_http_client esp_netif
        esp_wifi esp-tls mbedtls cjson log)
