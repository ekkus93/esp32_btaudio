/**
 * i2s_frame_extract — pure payload extraction for the S3->WROOM32 I2S link.
 *
 * Link contract (see esp_i2s_source/docs/SPEC.md §3.3): the S3 slave-TX sends
 * 16 significant bits + 16 zero-pad bits per 32-bit slot, two slots (L,R) per
 * frame. The ESP32-classic master-RX capture lands those two payload halves
 * at a 16-bit phase that shifts per enable session: viewed as four 16-bit
 * halves per 64-bit frame, the payload occupies TWO of the four offsets
 * (observed on hardware: {1,3} both-high, {0,2} both-low, {2,3}/{0,1}
 * packed-in-one-word). Detection finds the two energetic offsets; extraction
 * emits them in wire order (word first, high half before low — MSB is on the
 * wire first).
 *
 * Pure C, no ESP-IDF dependencies — host-tested in
 * test/host_test/test_i2s_frame_extract.c.
 */

#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Sentinel: no phase detected (input had no energy). */
#define I2S_FRAME_PHASE_NONE (-1)

/**
 * Detect which two of the four 16-bit half-offsets per frame carry payload.
 *
 * @param halves   captured data as 16-bit halves (little-endian halves of
 *                 little-endian 32-bit DMA words)
 * @param nhalves  number of halves available (>= 64, i.e. >= 16 frames,
 *                 for a meaningful answer; scans at most 256 frames)
 * @return phase byte ((first_offset << 4) | second_offset) in wire order,
 *         or I2S_FRAME_PHASE_NONE if the block carries no energy (all zero /
 *         too short). A detected phase is only as good as the block: callers
 *         should re-detect per block — the phase is constant within a
 *         session but shifts across channel enables.
 */
int i2s_frame_extract_detect(const uint16_t *halves, size_t nhalves);

/**
 * Extract the payload sample stream using a detected phase.
 *
 * Emits 2 samples (L,R in wire order) per 4 input halves. Safe for IN-PLACE
 * use (out aliasing halves): each frame's two halves are read into
 * temporaries before either output is written.
 *
 * @param halves   captured halves (may alias @p out)
 * @param nhalves  number of halves available
 * @param phase    value from i2s_frame_extract_detect()
 * @param out      output samples; capacity >= (nhalves / 4) * 2
 * @return number of int16 samples written ((nhalves / 4) * 2), or 0 if
 *         @p phase is I2S_FRAME_PHASE_NONE / invalid.
 */
size_t i2s_frame_extract(const uint16_t *halves, size_t nhalves, int phase,
                         int16_t *out);

/**
 * Like i2s_frame_extract(), but a block with no usable phase becomes silence
 * of the same length instead of nothing.
 *
 * The capture clock paces the stream whether or not anything drives the data
 * line, so "no payload found" still stands for (nhalves / 4) frames of time.
 * Returning those frames as zeros keeps the consumer fed at the right rate.
 *
 * @return number of int16 samples written: always (nhalves / 4) * 2, or 0 if
 *         @p halves or @p out is NULL.
 */
size_t i2s_frame_extract_or_silence(const uint16_t *halves, size_t nhalves,
                                    int phase, int16_t *out);

/**
 * Consecutive blocks a NEW detected phase must persist before it replaces the
 * locked one. The link phase is constant within a session (see contract
 * above), so a lone deviating block is detection noise — only a sustained
 * change (a genuine channel-enable slip) should re-lock. At ~1 block per
 * ~11 ms this is ~90 ms of evidence: rare enough to never chase noise, quick
 * enough that a real slip recovers almost inaudibly.
 */
#define I2S_FRAME_PHASE_HOLD_BLOCKS 8

/**
 * Hysteresis for the per-block phase decision. Without it, re-detecting every
 * block lets spurious single-block picks (or pathological 2-of-4 offsets)
 * flip the lock constantly — heard as static, since each switch reinterprets
 * the sample lanes mid-stream.
 *
 * @param locked          currently locked phase (I2S_FRAME_PHASE_NONE if none)
 * @param detected        this block's detect() result (may be PHASE_NONE)
 * @param candidate       [in/out] pending challenger phase across calls
 * @param candidate_count [in/out] consecutive blocks the challenger has held
 * @return the phase to use this block:
 *   - PHASE_NONE detected (silent block) -> keep @p locked
 *   - nothing locked yet -> adopt @p detected immediately
 *   - detected == locked -> reaffirm (clears any challenger)
 *   - a different phase -> keep @p locked until the SAME challenger has
 *     persisted I2S_FRAME_PHASE_HOLD_BLOCKS consecutive blocks, then switch
 */
int i2s_frame_phase_hold(int locked, int detected,
                         int *candidate, int *candidate_count);

#ifdef __cplusplus
}
#endif
