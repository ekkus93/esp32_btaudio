#include "bt_afh.h"

#include <string.h>

#include "bt_real_stack.h"
#include "esp_log.h"

#if BT_MANAGER_REAL_STACK && !defined(UNIT_TEST)
#include "esp_gap_bt_api.h"
#include "freertos/FreeRTOS.h"
#endif

static const char *TAG = "BT_AFH";

/* ---- pure helpers ---- */

unsigned bt_afh_count(const uint8_t map[BT_AFH_MAP_BYTES])
{
    unsigned n = 0U;
    for (unsigned ch = 0U; ch < BT_AFH_CHANNELS; ++ch) {
        if ((map[ch / 8U] & (uint8_t)(1U << (ch % 8U))) != 0U) n++;
    }
    return n;
}

void bt_afh_map_all(uint8_t map[BT_AFH_MAP_BYTES])
{
    memset(map, 0xff, BT_AFH_MAP_BYTES - 1U);
    map[BT_AFH_MAP_BYTES - 1U] = 0x7f;
}

bool bt_afh_map_valid(const uint8_t map[BT_AFH_MAP_BYTES])
{
    if ((map[BT_AFH_MAP_BYTES - 1U] & 0x80U) != 0U) return false;
    return bt_afh_count(map) >= BT_AFH_MIN_CHANNELS;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool parse_hex_bytes(const char *hex, uint8_t *out, size_t bytes)
{
    if (hex == NULL || strlen(hex) != bytes * 2U) return false;
    for (size_t i = 0U; i < bytes; ++i) {
        const int hi = hex_value(hex[i * 2U]);
        const int lo = hex_value(hex[i * 2U + 1U]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

bool bt_afh_map_parse(const char *hex, uint8_t map[BT_AFH_MAP_BYTES])
{
    uint8_t parsed[BT_AFH_MAP_BYTES];
    if (!parse_hex_bytes(hex, parsed, sizeof(parsed))) return false;
    memcpy(map, parsed, sizeof(parsed));
    return true;
}

void bt_afh_map_format(const uint8_t map[BT_AFH_MAP_BYTES], char out[21])
{
    static const char digits[] = "0123456789ABCDEF";
    for (size_t i = 0U; i < BT_AFH_MAP_BYTES; ++i) {
        out[i * 2U] = digits[map[i] >> 4];
        out[i * 2U + 1U] = digits[map[i] & 0x0fU];
    }
    out[20] = '\0';
}

bool bt_afh_wifi_parse(const char *hex, uint8_t strength[BT_AFH_WIFI_CHANNELS])
{
    uint8_t parsed[BT_AFH_WIFI_CHANNELS];
    if (!parse_hex_bytes(hex, parsed, sizeof(parsed))) return false;
    for (size_t i = 0U; i < sizeof(parsed); ++i) {
        if (parsed[i] > BT_AFH_WIFI_STRENGTH_MAX) return false;
    }
    memcpy(strength, parsed, sizeof(parsed));
    return true;
}

/* A 20 MHz Wi-Fi channel puts most of its power within 9 MHz of its centre
 * and still a good deal out to 11 MHz. Bluetooth channel k sits at
 * 2402 + k MHz, Wi-Fi channel c at 2407 + 5c MHz. */
#define WIFI_CORE_MHZ 9
#define WIFI_EDGE_MHZ 11

void bt_afh_map_from_wifi(const uint8_t strength[BT_AFH_WIFI_CHANNELS],
                          uint8_t map[BT_AFH_MAP_BYTES])
{
    /* How badly each Bluetooth channel is disturbed: the strongest Wi-Fi
     * network over it, at half weight on that network's edge. */
    uint8_t disturbed[BT_AFH_CHANNELS];
    for (unsigned ch = 0U; ch < BT_AFH_CHANNELS; ++ch) {
        const int mhz = 2402 + (int)ch;
        unsigned worst = 0U;
        for (unsigned w = 0U; w < BT_AFH_WIFI_CHANNELS; ++w) {
            unsigned level = strength[w];
            if (level > BT_AFH_WIFI_STRENGTH_MAX) {
                level = BT_AFH_WIFI_STRENGTH_MAX;
            }
            if (level < BT_AFH_WIFI_IGNORE_BELOW) continue;
            const int centre = 2407 + 5 * (int)(w + 1U);
            const int away = mhz > centre ? mhz - centre : centre - mhz;
            if (away > WIFI_EDGE_MHZ) continue;
            if (away > WIFI_CORE_MHZ) level = (level + 1U) / 2U;
            if (level > worst) worst = level;
        }
        disturbed[ch] = (uint8_t)worst;
    }

    memset(map, 0, BT_AFH_MAP_BYTES);
    unsigned open = 0U;
    for (unsigned ch = 0U; ch < BT_AFH_CHANNELS; ++ch) {
        if (disturbed[ch] == 0U) {
            map[ch / 8U] |= (uint8_t)(1U << (ch % 8U));
            open++;
        }
    }
    /* Too few left: reopen the least disturbed, the lowest channel first
     * among equals so the result does not depend on anything else. */
    while (open < BT_AFH_MIN_CHANNELS) {
        unsigned best = BT_AFH_CHANNELS;
        for (unsigned ch = 0U; ch < BT_AFH_CHANNELS; ++ch) {
            if ((map[ch / 8U] & (uint8_t)(1U << (ch % 8U))) != 0U) continue;
            if (best == BT_AFH_CHANNELS || disturbed[ch] < disturbed[best]) {
                best = ch;
            }
        }
        map[best / 8U] |= (uint8_t)(1U << (best % 8U));
        open++;
    }
}

/* ---- state ---- */

static struct {
    bt_afh_status_t status;
    bool initialised;
    bool call_active;
    /* The map the controller last accepted, and whether that is the wanted
     * one (status.map). */
    uint8_t controller_map[BT_AFH_MAP_BYTES];
    bool satisfied;
    /* A task is handing maps to the controller. Only one does at a time,
     * and it goes on until the controller has the wanted map, so two
     * hand-overs can never overtake each other. */
    bool busy;
} s_afh;

#ifdef UNIT_TEST
static bt_afh_apply_hook_t s_apply_hook;

void bt_afh_set_apply_hook_for_test(bt_afh_apply_hook_t hook)
{
    s_apply_hook = hook;
}

void bt_afh_reset_for_test(void)
{
    memset(&s_afh, 0, sizeof(s_afh));
}
#endif

/* Commands arrive on the command task, call events on the Bluetooth callback
 * task. The state is small and copied under a lock; the stack is called
 * outside it. */
#if BT_MANAGER_REAL_STACK && !defined(UNIT_TEST)
static portMUX_TYPE s_afh_lock = portMUX_INITIALIZER_UNLOCKED;
#define AFH_LOCK() portENTER_CRITICAL(&s_afh_lock)
#define AFH_UNLOCK() portEXIT_CRITICAL(&s_afh_lock)
#else
#define AFH_LOCK() ((void)0)
#define AFH_UNLOCK() ((void)0)
#endif

static void ensure_initialised_locked(void)
{
    if (s_afh.initialised) return;
    s_afh.initialised = true;
    s_afh.status.source = BT_AFH_SOURCE_DEFAULT;
    bt_afh_map_all(s_afh.status.map);
    s_afh.status.channels = BT_AFH_CHANNELS;
    s_afh.status.last_result = ESP_OK;
    /* All channels is what the controller starts with. */
    bt_afh_map_all(s_afh.controller_map);
    s_afh.satisfied = true;
}

static esp_err_t hand_to_controller(const uint8_t map[BT_AFH_MAP_BYTES])
{
#if defined(UNIT_TEST)
    return s_apply_hook != NULL ? s_apply_hook(map) : ESP_OK;
#elif BT_MANAGER_REAL_STACK
    esp_bt_gap_afh_channels channels;
    memcpy(channels, map, sizeof(channels));
    return esp_bt_gap_set_afh_channels(channels);
#else
    (void)map;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

/* How often one caller hands over in a row when the wanted map keeps
 * changing under it. What is left is picked up by the next request or the
 * next call end. */
#define BT_AFH_MAX_ROUNDS 4

/* Bring the controller in line with the wanted map. Called after every
 * change of the wanted map or of the call state, from any task. The caller
 * that finds another one at work leaves it to that one, which looks at the
 * wanted map and the call state afresh before every hand-over and again
 * after it. A refused hand-over leaves the map wanted and not satisfied: it
 * is reported, and the next request (the same map included) or call end
 * tries again. */
static esp_err_t reconcile(void)
{
    esp_err_t result = ESP_OK;

    AFH_LOCK();
    if (s_afh.busy) {
        AFH_UNLOCK();
        return ESP_OK;
    }
    s_afh.busy = true;
    for (int round = 0; round < BT_AFH_MAX_ROUNDS; round++) {
        if (s_afh.satisfied) {
            s_afh.status.pending = false;
            break;
        }
        if (s_afh.call_active) {
            /* Not during a call: the change of hopping pattern is audible.
             * It waits for the call's end. */
            if (!s_afh.status.pending &&
                s_afh.status.deferred != UINT32_MAX) {
                s_afh.status.deferred++;
            }
            s_afh.status.pending = true;
            break;
        }
        s_afh.status.pending = false;
        uint8_t map[BT_AFH_MAP_BYTES];
        memcpy(map, s_afh.status.map, sizeof(map));
        AFH_UNLOCK();

        result = hand_to_controller(map);
        char text[21];
        bt_afh_map_format(map, text);
        ESP_LOGI(TAG, "channel map %s (%u channels): result 0x%x", text,
                 bt_afh_count(map), (unsigned)result);

        AFH_LOCK();
        s_afh.status.last_result = result;
        if (result != ESP_OK) {
            /* Refused. If that map is still the wanted one, this is where
             * it ends for now (see above). If a newer one was asked for
             * meanwhile, the refusal concerned a map nobody wants any more
             * and must not hold the newer one up. */
            if (memcmp(s_afh.status.map, map, BT_AFH_MAP_BYTES) == 0) break;
            s_afh.satisfied = memcmp(s_afh.status.map, s_afh.controller_map,
                                     BT_AFH_MAP_BYTES) == 0;
            continue;
        }
        if (s_afh.status.applied != UINT32_MAX) s_afh.status.applied++;
        memcpy(s_afh.controller_map, map, sizeof(map));
        /* A newer map may have been asked for meanwhile: then the
         * controller does not have the wanted one yet, and the loop goes
         * on with that. */
        s_afh.satisfied =
            memcmp(s_afh.status.map, map, BT_AFH_MAP_BYTES) == 0;
    }
    s_afh.busy = false;
    AFH_UNLOCK();
    return result;
}

static esp_err_t want(bt_afh_source_t source,
                      const uint8_t map[BT_AFH_MAP_BYTES])
{
    AFH_LOCK();
    ensure_initialised_locked();
    s_afh.status.source = source;
    /* The same map again (the S3 reports every two minutes) needs nothing
     * if the controller has it, if it is waiting for the call's end, or if
     * a hand-over is under way (that one ends with the wanted map). A map
     * the controller refused is none of these: it is tried again. */
    const bool same = memcmp(s_afh.status.map, map, BT_AFH_MAP_BYTES) == 0;
    if (same && (s_afh.satisfied || s_afh.status.pending || s_afh.busy)) {
        AFH_UNLOCK();
        return ESP_OK;
    }
    if (!same) {
        memcpy(s_afh.status.map, map, BT_AFH_MAP_BYTES);
        s_afh.status.channels = bt_afh_count(map);
        /* While a hand-over is under way the controller's map is about to
         * change; the task doing it compares again when it is back. */
        s_afh.satisfied = !s_afh.busy &&
            memcmp(s_afh.controller_map, map, BT_AFH_MAP_BYTES) == 0;
        if (s_afh.satisfied) s_afh.status.pending = false;
    }
    AFH_UNLOCK();
    return reconcile();
}

esp_err_t bt_afh_set_map(const uint8_t map[BT_AFH_MAP_BYTES])
{
    if (map == NULL || !bt_afh_map_valid(map)) return ESP_ERR_INVALID_ARG;
    return want(BT_AFH_SOURCE_MAP, map);
}

esp_err_t bt_afh_set_from_wifi(const uint8_t strength[BT_AFH_WIFI_CHANNELS])
{
    if (strength == NULL) return ESP_ERR_INVALID_ARG;
    uint8_t map[BT_AFH_MAP_BYTES];
    bt_afh_map_from_wifi(strength, map);
    return want(BT_AFH_SOURCE_WIFI, map);
}

esp_err_t bt_afh_set_default(void)
{
    uint8_t map[BT_AFH_MAP_BYTES];
    bt_afh_map_all(map);
    return want(BT_AFH_SOURCE_DEFAULT, map);
}

void bt_afh_note_call_active(bool active)
{
    AFH_LOCK();
    ensure_initialised_locked();
    s_afh.call_active = active;
    AFH_UNLOCK();
    /* A map that waited for the call's end, or one the controller refused
     * earlier, is due now. */
    if (!active) (void)reconcile();
}

void bt_afh_get_status(bt_afh_status_t *out)
{
    if (out == NULL) return;
    AFH_LOCK();
    ensure_initialised_locked();
    *out = s_afh.status;
    AFH_UNLOCK();
}
