idf_component_register(SRCS "app_web.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES app_store esp_http_server esp_hw_support mbedtls log)
