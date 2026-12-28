#pragma once

/*
 * Which Bluetooth channels the controller may hop on (AFH host channel
 * classification).
 *
 * As the central of a link the ESP32 picks the hopping channels. It does not
 * avoid busy Wi-Fi channels well by itself: with an LG HBS750 in a room with
 * Wi-Fi on channels 1, 6, 9 and 11, HFP calls lost 12-15% of their frames on
 * all 79 channels and 2-8% on the channels a laptop's controller had chosen
 * for the same headset. The WROOM-32 cannot run Wi-Fi beside Bluetooth, so
 * the knowledge comes from outside: the ESP32-S3 controller scans Wi-Fi and
 * reports what it sees (command AFH WIFI), or a map is given outright (AFH
 * SET).
 *
 * The map has one bit per channel, channel 0 in bit 0 of byte 0, as in the
 * HCI command. Bit 7 of byte 9 does not exist as a channel and is always 0.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BT_AFH_MAP_BYTES 10U
#define BT_AFH_CHANNELS 79U
/* The specification asks for 20. A map of exactly 20 set during a call hung
 * the ESP32 controller once; keep some distance from the minimum. */
#define BT_AFH_MIN_CHANNELS 24U
#define BT_AFH_WIFI_CHANNELS 13U
/* Wi-Fi strength as reported: 0 = nothing heard on that channel, otherwise
 * RSSI + 100, limited to 1..100 (-99 dBm .. 0 dBm). */
#define BT_AFH_WIFI_STRENGTH_MAX 100U
/* A Wi-Fi network weaker than this (-80 dBm) does not close a channel. */
#define BT_AFH_WIFI_IGNORE_BELOW 20U

typedef enum {
    BT_AFH_SOURCE_DEFAULT = 0,  /* all channels, the controller decides */
    BT_AFH_SOURCE_MAP,          /* a map given with AFH SET */
    BT_AFH_SOURCE_WIFI,         /* derived from a Wi-Fi report */
} bt_afh_source_t;

typedef struct {
    bt_afh_source_t source;
    uint8_t map[BT_AFH_MAP_BYTES];   /* the map wanted */
    unsigned channels;               /* channels open in it */
    bool pending;                    /* waiting for the call to end */
    uint32_t applied;                /* maps handed to the controller */
    uint32_t deferred;               /* maps that had to wait for a call */
    esp_err_t last_result;           /* of the last hand-over */
} bt_afh_status_t;

/* ---- pure helpers ---- */
unsigned bt_afh_count(const uint8_t map[BT_AFH_MAP_BYTES]);
void bt_afh_map_all(uint8_t map[BT_AFH_MAP_BYTES]);
bool bt_afh_map_valid(const uint8_t map[BT_AFH_MAP_BYTES]);
/* 20 hex digits, byte 0 first. */
bool bt_afh_map_parse(const char *hex, uint8_t map[BT_AFH_MAP_BYTES]);
void bt_afh_map_format(const uint8_t map[BT_AFH_MAP_BYTES], char out[21]);
/* 26 hex digits: one byte of strength for each of Wi-Fi channels 1..13. */
bool bt_afh_wifi_parse(const char *hex, uint8_t strength[BT_AFH_WIFI_CHANNELS]);
/* Close the Bluetooth channels under each Wi-Fi network heard, then, if
 * fewer than BT_AFH_MIN_CHANNELS are left, reopen the least disturbed ones. */
void bt_afh_map_from_wifi(const uint8_t strength[BT_AFH_WIFI_CHANNELS],
                          uint8_t map[BT_AFH_MAP_BYTES]);

/* ---- state ---- */
/* Each of these hands the map to the controller, or keeps it until the
 * running call has ended (bt_afh_note_call_active(false)). */
esp_err_t bt_afh_set_map(const uint8_t map[BT_AFH_MAP_BYTES]);
esp_err_t bt_afh_set_from_wifi(const uint8_t strength[BT_AFH_WIFI_CHANNELS]);
esp_err_t bt_afh_set_default(void);
void bt_afh_note_call_active(bool active);
void bt_afh_get_status(bt_afh_status_t *out);

#ifdef UNIT_TEST
typedef esp_err_t (*bt_afh_apply_hook_t)(const uint8_t map[BT_AFH_MAP_BYTES]);
void bt_afh_set_apply_hook_for_test(bt_afh_apply_hook_t hook);
void bt_afh_reset_for_test(void);
#endif

#ifdef __cplusplus
}
#endif
