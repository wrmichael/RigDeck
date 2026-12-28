set(srcs "app_main.cpp" "usb_radio.cpp" "net.cpp" "web.cpp" "peers_net.cpp" "kiss_net.cpp" "bbs_telnet.cpp" "rxstream.cpp" "speaker.cpp" "gps_module.cpp" "ota.cpp" "memtrace.c" "netdiag.cpp" "https_srv.cpp" "auth.cpp" "rng.c" "crashinfo.c" "stallwd.cpp" "logo_font.c" "lv_mem_psram.c")
if(IDF_TARGET STREQUAL "esp32p4")
    # Wi-Fi chip (ESP32-C6 co-processor) version and firmware update over ESP-Hosted
    # (a dependency in idf_component.yml, so its headers are already available here).
    list(APPEND srcs "wifi_chip.cpp")
    # microSD card for the log (the Waveshare BSP mounts it)
    list(APPEND srcs "sdcard.c" "sdlog.cpp" "mapfile.cpp" "updcheck.cpp" "k0dog.cpp" "ctydat.cpp" "parks_srv.cpp" "mailer.cpp" "worklist.cpp" "qrz.cpp")
endif()
if(CONFIG_IC7100_DISPLAY)
    # On-device touch interface (LVGL) for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B.
    list(APPEND srcs "ui.cpp" "display.c" "ppa_soft.c" "dsi_guard.c" "spacewx.cpp")
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "."
    PRIV_REQUIRES core fatfs sdmmc esp_driver_sdmmc esp_app_format esp_wifi esp_netif esp_event nvs_flash esp_http_server spiffs esp_timer lwip esp_driver_uart esp_driver_gpio esp_partition app_update mbedtls esp_http_client esp-tls esp_https_server bootloader_support hal esp_driver_ppa esp_mm esp_lcd esp_hal_lcd esp_driver_dma
    EMBED_FILES "web/icon.png")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error -Wno-format -Wno-missing-field-initializers)
# Not time-critical, compiled for size: the factory partition (3 MB, written by USB / the web flasher) is nearly full.
# Compiled for size (3 MB factory partition); not usb_radio, speaker, rxstream, display (audio and drawing paths)
set_source_files_properties(ctydat.cpp parks_srv.cpp qrz.cpp ui.cpp mailer.cpp https_srv.cpp auth.cpp web.cpp net.cpp worklist.cpp ota.cpp
    app_main.cpp sdlog.cpp wifi_chip.cpp k0dog.cpp peers_net.cpp updcheck.cpp mapfile.cpp kiss_net.cpp bbs_telnet.cpp netdiag.cpp
    gps_module.cpp PROPERTIES COMPILE_OPTIONS "-Os")
# Crash report kept across the restart (crashinfo.c)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=httpd_register_uri_handler" "-Wl,--wrap=esp_random" "-Wl,--wrap=esp_fill_random" "-Wl,--wrap=esp_panic_handler" "-Wl,--wrap=_esp_error_check_failed" "-Wl,--wrap=esp_restart"
    "-Wl,-u,__wrap_esp_panic_handler" "-Wl,-u,__wrap_esp_random" "-Wl,-u,__wrap_esp_fill_random" "-Wl,-u,__wrap__esp_error_check_failed" "-Wl,-u,__wrap_esp_restart")

# The web pages are kept in flash gzip-compressed (index.html 137 kB -> about 49 kB) and sent with
# Content-Encoding: gzip; every browser unpacks them. They are compressed at build time from main/web.
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    idf_build_get_property(python PYTHON)
    foreach(page index multi)
        set(gz "${CMAKE_CURRENT_BINARY_DIR}/${page}.html.gz")
        add_custom_command(OUTPUT "${gz}"
            COMMAND "${python}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/gzip_file.py"
                    "${CMAKE_CURRENT_SOURCE_DIR}/web/${page}.html" "${gz}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/${page}.html" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/gzip_file.py"
            VERBATIM)
        add_custom_target(${page}_html_gz DEPENDS "${gz}")
        add_dependencies(${COMPONENT_LIB} ${page}_html_gz)
        target_add_binary_data(${COMPONENT_LIB} "${gz}" BINARY)
    endforeach()
endif()
if(CONFIG_IC7100_DISPLAY)
    # The stall detector notes what each LVGL draw thread is drawing (stallwd.cpp)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=lv_draw_label_iterate_characters"
        "-Wl,-u,__wrap_lv_draw_label_iterate_characters")
    # Screen rotation done by the CPU, not the PPA (ppa_soft.c)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=ppa_do_scale_rotate_mirror" "-Wl,-u,__wrap_ppa_do_scale_rotate_mirror")
    # The screen's video feed is watched for underruns (dsi_guard.c)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_intr_alloc" "-Wl,-u,__wrap_esp_intr_alloc")
endif()
