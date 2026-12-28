# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# ESP-IDF 6.1 sizes AVDTP for the endpoints this device registers (one), and
# the same number caps how many of the peer's endpoints are kept from its
# discovery answer (avdt_msg_prs_discover_rsp). A headset that lists a codec
# we do not have first (LG HBS750: aptX, then SBC) then looks as if it had no
# SBC endpoint and A2DP fails with "stream connection failed". Keep up to four
# of the peer's endpoints; still register one of our own. Each one costs 448
# bytes of RAM that is never freed, and this heap is short: two was not enough
# for that headset, four is, six worked but is not needed.
idf_build_set_property(COMPILE_DEFINITIONS "AVDT_NUM_SEPS=4" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS "BTA_AV_MAX_SEPS=1" APPEND)
project(esp_bt_audio_source)

# SPIFFS partition removed (Phase 5) - reclaimed 1MB of flash space
