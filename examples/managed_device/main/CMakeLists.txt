idf_component_register(SRCS "main.cpp" "mqtt_settings.cpp" "portal_settings.cpp" INCLUDE_DIRS "."
                       REQUIRES device_storage device_tls device_auth device_network device_ota device_web
                                device_time device_mqtt esp_https_server)
