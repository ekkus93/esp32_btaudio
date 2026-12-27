#pragma once

#include <stdbool.h>

/* Move a finished media packet (a Bluedroid BT_HDR buffer of 4,112 bytes) to a
 * buffer that fits it. Returns the buffer to use from now on; the one passed
 * in is freed when it is another. NULL gives NULL. */
void *bt_a2dp_tx_shrink(void *buf);

/* The A2DP data callback handed the stack audio: what the calling task queues
 * next is the media packet made of it. */
void bt_a2dp_tx_note_audio(void);

/* bt_events_a2dp_data.c. Asked once per finished packet: must it be dropped
 * because the heap is low? */
bool bt_events_a2dp_drop_packet_for_heap(void);
