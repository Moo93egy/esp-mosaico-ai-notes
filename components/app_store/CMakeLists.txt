idf_component_register(SRCS "app_store.c" "app_notes_store.c" "app_todo.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES nvs_flash mbedtls log)
