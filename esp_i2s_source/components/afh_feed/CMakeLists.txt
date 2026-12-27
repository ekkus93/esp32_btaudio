# afh_feed — tells the WROOM32 which Wi-Fi channels are busy, so its Bluetooth
# link can hop around them (the WROOM32 cannot scan Wi-Fi beside Bluetooth).
# afh_report.c is the pure part (host-tested); afh_feed.c scans and sends.
idf_component_register(SRCS "afh_report.c" "afh_feed.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_wifi bt_link)
