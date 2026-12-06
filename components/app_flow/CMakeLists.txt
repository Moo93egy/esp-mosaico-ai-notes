idf_component_register(SRCS "app_flow.c" "app_flow_text.c" "app_flow_todos.c"
    INCLUDE_DIRS "include"
    REQUIRES esp-gsp
    PRIV_REQUIRES app_notes_ui app_recorder app_store app_web esp_netif mbedtls log)
