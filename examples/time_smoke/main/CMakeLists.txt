idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "." REQUIRES device_time esp_event esp_netif)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
