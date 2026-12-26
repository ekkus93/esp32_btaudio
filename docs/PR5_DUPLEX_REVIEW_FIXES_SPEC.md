# PR #5 — Duplex audio review fixes

[Implementation checklist](PR5_DUPLEX_REVIEW_FIXES_TODO.md) · [Pull request](https://github.com/ekkus93/esp32_btaudio/pull/5) · [Reviewed revision](https://github.com/ekkus93/esp32_btaudio/commit/b251691a4e99a473ea72de2502afe4c899daec47)

**Status** — Proposed fixes for ESP-IDF 6.1. All seven findings are open.

The review covered the WROOM-32 Bluetooth source and the ESP32-S3 microphone receiver. The identifiers below match the review order. Paths under `bt_manager/` and `audio_processor/` are relative to `esp_bt_audio_source/components/`.

| ID | Priority | Required outcome | Evidence at the reviewed revision |
| --- | --- | --- | --- |
| [R1](#r1) | High | Bluetooth device tests build without Bluedroid | Clean device-test build failed |
| [R2](#r2) | High | A short call cannot strand A2DP in suspend | Delayed suspend reproduced on host |
| [R3](#r3) | High | Explicit disconnect cancels every pending page | Takeover retry reproduced with a fake timer |
| [R4](#r4) | Medium | HFP detects starvation of the playback ring | Empty-ring integration test reproduced the missed alert |
| [R5](#r5) | Medium | Each new ACL gets the correct sniff policy | IDF source inspection and a policy-call probe |
| [R6](#r6) | Medium | Reconnect attempts are bounded and cancellable | Two failures reproduced with a fake timer |
| [R7](#r7) | Medium | The S3 requests a 200 ms microphone read timeout | Driver API and tick configuration inspection |

The existing host suites passed 103 Bluetooth and 28 S3 targets. The additional review probes ran in temporary copies. The checklist calls for permanent regressions that exercise the same paths as the firmware.

## R1

### Build the Bluetooth Unity image without the real stack

`esp_bt_audio_source/test/test_bluetooth` sets `CONFIG_APP_NO_BLOBS=y` and still defines `ESP_PLATFORM`. The latter alone selects the private codec in [bt_hfp_msbc.c](../esp_bt_audio_source/components/bt_manager/bt_hfp_msbc.c), although [CMakeLists.txt](../esp_bt_audio_source/components/bt_manager/CMakeLists.txt) omits its headers. The first error is a missing `oi_codec_sbc.h`.

Use the same real-stack condition for source selection, public declarations, private include directories and link options. Keep the host codec stand-in and downlink stubs available to the mock device build. Exclude the real sender and raw SCO implementation there. Provide mock definitions for both new ACL notification functions so linking the GAP callback does not pull in the production connection manager alongside its mocks.

**Acceptance** — A clean build produces `esp_bt_audio_source_test_bluetooth.bin` without missing SBC headers, unresolved HFP/BTM/OSI symbols or duplicate connection-manager definitions. A temporary build with those changes passed during review. CI must also build the production image with the real codec, sender and ACL wrapper enabled. Preserve the tracked production HFP/SCO settings.

## R2

### Return playback to A2DP after an asynchronous suspend

[bt_hfp_manager_fd16.c](../esp_bt_audio_source/components/bt_manager/bt_hfp_manager_fd16.c) clears the pending restart when SCO closes, even if A2DP still reports streaming. A later suspend then has no matching restart. Treat command submission, acknowledgement and observed audio state as distinct events.

| Event | Required behavior |
| --- | --- |
| HFP_FULL needs playback while A2DP is streaming | Issue one suspend for this stream. Keep the HFP reader stopped until A2DP relinquishes playback. |
| SCO closes or the mode changes before suspend completes | Retain the obligation to resume this stream. Do not issue START while it still reports streaming. |
| The matching suspend arrives | If HFP still owns playback, start its reader. Otherwise request A2DP START once. |
| The call ends after suspension | Stop the HFP reader and request START once for the stream suspended locally. |
| STARTED arrives | Finish the handoff and clear the completed request. Duplicate events must be harmless. |
| Submission fails or the stack rejects a command | Release the failed request, expose the failure and allow bounded recovery. Do not wait indefinitely for a state change that will never arrive. |
| The A2DP binding ends or changes | Discard the old request. Never restart another peer or a stream paused independently by the user or peer. |

Handle `ESP_A2D_MEDIA_CTRL_ACK_EVT` in [bt_events_a2dp.c](../esp_bt_audio_source/components/bt_manager/bt_events_a2dp.c). IDF 6.1 supplies command and status only. Serialize outstanding commands and use the current binding and observed state to decide whether an acknowledgement applies. Preserve the stream identity across SCO teardown. Keep retries bounded even when the policy input cache sees identical inputs.

**Acceptance** — Both orders of SCO disconnect and A2DP suspend restore a locally suspended stream exactly once. Failed acknowledgements, a remote pause, a replaced binding and duplicate events cannot trigger an unrelated restart or simultaneous ring readers.

## R3

### Make disconnect authoritative over deferred reconnect work

In [bt_connection_manager.c](../esp_bt_audio_source/components/bt_manager/bt_connection_manager.c), the takeover retry runs before the normal target check. Clearing the target during the 1.5 s retry delay still permits a second page. The timer, Bluetooth callbacks and command handler also access shared state concurrently.

Use one serialized owner for reconnect decisions. A suitable design is to post timer expirations and connection events to the Bluetooth application task, with a synchronized cancellation boundary for commands. Moving only the timer callback leaves the other writers concurrent.

- Associate each scheduled operation with an immutable round identifier, attempt kind and target. A stale expiration must retain its original identity even if a timer is reused.
- On explicit disconnect, invalidate pending work before acknowledging the command. Cancel ordinary and takeover waits, clear candidate and saved-round state, and restore the default page timeout. An already submitted open must follow the disconnect path and cannot start another retry round.
- Apply equivalent invalidation during teardown and owner replacement. Recheck the current operation before submitting an open. Keep callback-owned storage alive until callbacks have quiesced.
- Keep the timer callback short. Use a nonblocking notification and handle dispatch failure explicitly. Avoid sleeping in Bluetooth callbacks and holding a state lock across stack calls.

**Acceptance** — Clearing the target before expiry, after expiry but before dispatch, or during an in-flight attempt produces zero new pages after cancellation. Old events cannot authorize a page in a later round. A subsequent explicit connection still works.

## R4

### Carry playback starvation through HFP conversion

[audio_processor_read.c](../esp_bt_audio_source/components/audio_processor/audio_processor_read.c) pads short reads and reports the requested length. [hfp_downlink.c](../esp_bt_audio_source/components/audio_processor/hfp_downlink.c) therefore treats padding as valid PCM. With an empty ring, 20 silent CVSD frames registered as 20 full frames, zero underruns and zero silence bytes.

Preserve the full-length, zero-filled A2DP API. Give the HFP pump a way to distinguish source samples from inserted padding for each read. Either pass actual availability to the pump and pad at frame assembly, or carry padding information through conversion and buffering. Keep source consumption bounded and preserve the audio timeline across partial reads.

- Classify transmitted frames by valid audio delivered after downmixing and resampling. Count each missing output PCM byte once. Count skipped slots once using the existing skipped-frame accounting.
- Valid zero-valued PCM, mute and intentional silence are valid audio. Never classify starvation by sample amplitude.
- Preserve the existing thresholds of 20 consecutive underruns to raise the alert and 133 consecutive clean frames to clear it. A session ending clears its own alert. Preserve unrelated degraded or faulted health and reject stale generations.

**Acceptance** — Starting with empty playback and downlink rings, 20 requests for 120-byte CVSD frames produce 20 silent frames, 2,400 padding bytes, zero full frames and one alert. Repeat at 240 PCM bytes per mSBC frame, before encoding. Verify partial reads, genuine silent PCM, recovery and the existing `HFP STATS` counters.

## R5

### Scope sniff suppression to the live ACL

IDF 6.1 can close a streaming A2DP connection without a preceding audio suspend. [bt_link_role.c](../esp_bt_audio_source/components/bt_manager/bt_link_role.c) caches the active reasons by MAC, so the same headset's next STARTED event can skip the policy call on its new link.

Invalidate the matching link's cached reasons on ACL teardown, even if no audio-stop event arrived. Start the next ACL with fresh policy state. While the ACL survives, remove only the reason for a profile that stopped or disconnected. Preserve the other profile's reason. An unrelated ACL event must leave the streaming peer's policy intact.

**Acceptance** — STARTED → ACL loss without SUSPEND → same-MAC reconnect → STARTED issues two sniff-disable calls, one per ACL. Duplicate STARTED on one ACL issues only one. With both profiles active, sniff stays blocked until the last reason clears.

## R6

### Separate a scheduled retry from a completed round

The deferred path increments the count when scheduling, so a pending fifth page appears to end the round. An immediate `esp_a2d_source_connect()` failure can also end it prematurely because there will be no asynchronous disconnect for that request.

Use the owner and cancellation rules from R3. Track a waiting timer, a submitted open and a finished round separately. Count each actual submission once, including synchronous failures. Scheduling or cancelling an unissued attempt consumes no attempt.

| Situation | Expected decision |
| --- | --- |
| Open fails synchronously | Route through the failure path immediately. Schedule the next permitted attempt without recursion or a blocking delay. |
| Four submissions failed and a fifth is waiting | A different eligible ACL cancels the pending page. The original peer's ACL does not count as a takeover. |
| Another device arrives during an outgoing open | Preserve the remaining budget, end the old open and process its terminal event once before paging the candidate. |
| The candidate fails | Try at most twice while fresh, including synchronous failures. Resume the old round with its remaining budget. |
| Five ordinary submissions failed | End the round, restore the normal page timeout and issue no sixth page. |

Preserve the 4 s ordinary delay, 1.5 s takeover retry delay and candidate eligibility while linked or within 30 s of ACL loss. Ensure production event routing feeds the state machine the same connection transitions as its tests.

**Acceptance** — Exercise all rows with a fake scheduler running the deferred logic. Check submitted MACs, counts, timer state and page-timeout restoration, including cancellation and a new round after a successful connection.

## R7

### Pass milliseconds to the S3 I2S driver

[mic_in.c](../esp_i2s_source/components/mic_in/mic_in.c) passes `pdMS_TO_TICKS(MIC_IN_READ_TIMEOUT_MS)` to `i2s_channel_read()`. At 100 Hz that passes 20 to a millisecond API. The driver converts the value again.

Pass `MIC_IN_READ_TIMEOUT_MS` directly. Retain the tick conversions for FreeRTOS semaphore waits and task delays.

**Acceptance** — The driver receives 200 at both 100 Hz and 1,000 Hz. With no clock, the reader reports `WAITING_FOR_CLOCK` after a timeout. Valid samples restore `RUNNING`, and `MIC STOP` completes within its existing 2 s allowance.
