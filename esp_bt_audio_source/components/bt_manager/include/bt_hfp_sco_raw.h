#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "bt_real_stack.h"

#if BT_MANAGER_REAL_STACK
#include "esp_hf_ag_api.h"

/* Send one CVSD frame (16-bit PCM) straight to Bluedroid's SCO transmit queue,
 * skipping the hands-free layer's packetiser.
 *
 * Only for a plain SCO link, where the stack reports a transmit frame size of
 * 0 and esp_hf_ag_audio_data_send() must not be used: its packetiser,
 * bta_ag_sco_data_send_cvsd(), then loops forever and the chip resets
 * (ESP-IDF v6.1). The packetiser only cuts frames to the link's size, so a
 * frame that is already the right size needs nothing from it.
 *
 * buffer comes from esp_hf_ag_audio_buff_alloc() with data_len set, and is
 * consumed whether or not the send works. Returns false when the frame could
 * not be handed over; the send itself happens later on the Bluetooth host
 * task, and its failures are counted in bt_hfp_sco_raw_failures().
 *
 * This uses Bluedroid functions that ESP-IDF does not export. On any ESP-IDF
 * version other than the one it was checked against it is compiled out:
 * bt_hfp_sco_raw_available() is false and nothing is sent. */
bool bt_hfp_sco_raw_available(void);
bool bt_hfp_sco_raw_send(uint16_t sync_conn_handle,
                         esp_hf_audio_buff_t *buffer);
/* Frames that reached the host task but were not accepted there. */
uint32_t bt_hfp_sco_raw_failures(void);
#endif
