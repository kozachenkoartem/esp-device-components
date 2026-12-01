idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "."
                       REQUIRES device_storage device_tls device_auth device_network device_ota device_web esp_https_server)
