#include "nvs_storage.h"
#include "platform_storage.h"
#include <string.h>
#include "esp_log.h"
#include <ctype.h>
#include <stdio.h>
#include <stdarg.h>
#include "esp_rom_sys.h"
#include "util_safe.h"

static const char* TAG = "nvs_storage";
/* TAG may be unused under some build configs; keep a quiet reference to avoid warnings */
static void __attribute__((unused)) nvs_storage_suppress_unused_tag(void) { (void)TAG; }
static const char* NVS_NAMESPACE = "bt_audio_cfg";

/* Platform storage wrappers - weak so tests can override for fault injection */
__attribute__((weak)) esp_err_t nvs_storage_flash_init(void) { return platform_storage_init(); }
__attribute__((weak)) esp_err_t nvs_storage_flash_erase(void) { return platform_storage_erase(); }
__attribute__((weak)) esp_err_t nvs_storage_open(const char* ns, platform_storage_mode_t mode, platform_storage_handle_t* h) { return platform_storage_open(ns, mode, h); }
__attribute__((weak)) esp_err_t nvs_storage_close(platform_storage_handle_t h) { return platform_storage_close(h); }
__attribute__((weak)) esp_err_t nvs_storage_get_i32(platform_storage_handle_t h, const char* key, int32_t* out) { return platform_storage_get_i32(h, key, out); }
__attribute__((weak)) esp_err_t nvs_storage_set_i32(platform_storage_handle_t h, const char* key, int32_t val) { return platform_storage_set_i32(h, key, val); }
__attribute__((weak)) esp_err_t nvs_storage_get_str(platform_storage_handle_t h, const char* key, char* buf, size_t* len) { return platform_storage_get_str(h, key, buf, len); }
__attribute__((weak)) esp_err_t nvs_storage_set_str(platform_storage_handle_t h, const char* key, const char* val) { return platform_storage_set_str(h, key, val); }
__attribute__((weak)) esp_err_t nvs_storage_get_blob(platform_storage_handle_t h, const char* key, void* buf, size_t* len) { return platform_storage_get_blob(h, key, buf, len); }
__attribute__((weak)) esp_err_t nvs_storage_set_blob(platform_storage_handle_t h, const char* key, const void* buf, size_t len) { return platform_storage_set_blob(h, key, buf, len); }
__attribute__((weak)) esp_err_t nvs_storage_erase_key(platform_storage_handle_t h, const char* key) { return platform_storage_erase_key(h, key); }
__attribute__((weak)) esp_err_t nvs_storage_commit(platform_storage_handle_t h) { return platform_storage_commit(h); }

#define safe_vsnprintf util_safe_vsnprintf
#define safe_snprintf util_safe_snprintf
#define safe_memset util_safe_memset
#define parse_mac_bytes util_parse_mac

esp_err_t nvs_storage_init(void)
{
    esp_err_t err = nvs_storage_flash_init();
    if (err == PLATFORM_ERR_STORAGE_NO_FREE_PAGES || err == PLATFORM_ERR_STORAGE_NEW_VERSION) {
        /* All NVS data (device name, paired list, volume, I2S pins, etc.) is
         * about to be erased.  Log prominently so field teams can diagnose why
         * a device reset to defaults after a firmware update. */
        ESP_LOGW(TAG, "NVS corrupt or version mismatch (err=0x%x) — erasing all NVS. "
                 "Device settings will reset to defaults.", err);
        esp_err_t erase_err = nvs_storage_flash_erase();
        if (erase_err != ESP_OK) {
            return erase_err;
        }
        err = nvs_storage_flash_init();
    }
    return err;
}

esp_err_t nvs_storage_get_volume(uint8_t* volume)
{
    if (!volume) {
    	return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READONLY, &h);
    if (err != ESP_OK) {
    	return err;
    }
    int32_t int32_value = 0;
    err = nvs_storage_get_i32(h, "volume", &int32_value);
    if (err == ESP_OK) {
    	*volume = (uint8_t)int32_value;
    }
    nvs_storage_close(h);
    return err == ESP_OK ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t nvs_storage_set_volume(uint8_t volume)
{
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
    	return err;
    }
    int32_t int32_value = volume;
    err = nvs_storage_set_i32(h, "volume", int32_value);
    if (err == ESP_OK) {
    	err = nvs_storage_commit(h);
    }
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_get_i2s_pins(int* bclk, int* word_select, int* din, int* dout)
{
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READONLY, &h);
    if (err != ESP_OK) {
    	return err;
    }
    /* Track the first hard error (anything other than NOT_FOUND).
     * NOT_FOUND is expected when the key was never stored; callers treat -1 as
     * "use default".  Any other failure (I/O, invalid handle, …) is unexpected
     * and must be surfaced so the caller does not silently use garbage pins. */
    esp_err_t first_err = ESP_OK;
    int32_t tmp;
    if (bclk) {
        err = nvs_storage_get_i32(h, "i2s_bclk", &tmp);
        if (err == ESP_OK) {
            *bclk = (int)tmp;
        } else {
            *bclk = -1;
            if (first_err == ESP_OK && err != PLATFORM_ERR_STORAGE_NOT_FOUND) {
                ESP_LOGE(TAG, "nvs_storage_get_i2s_pins: failed to read i2s_bclk (err=%d)", err);
                first_err = err;
            }
        }
    }
    if (word_select) {
        err = nvs_storage_get_i32(h, "i2s_ws", &tmp);
        if (err == ESP_OK) {
            *word_select = (int)tmp;
        } else {
            *word_select = -1;
            if (first_err == ESP_OK && err != PLATFORM_ERR_STORAGE_NOT_FOUND) {
                ESP_LOGE(TAG, "nvs_storage_get_i2s_pins: failed to read i2s_ws (err=%d)", err);
                first_err = err;
            }
        }
    }
    if (din) {
        err = nvs_storage_get_i32(h, "i2s_din", &tmp);
        if (err == ESP_OK) {
            *din = (int)tmp;
        } else {
            *din = -1;
            if (first_err == ESP_OK && err != PLATFORM_ERR_STORAGE_NOT_FOUND) {
                ESP_LOGE(TAG, "nvs_storage_get_i2s_pins: failed to read i2s_din (err=%d)", err);
                first_err = err;
            }
        }
    }
    if (dout) {
        err = nvs_storage_get_i32(h, "i2s_dout", &tmp);
        if (err == ESP_OK) {
            *dout = (int)tmp;
        } else {
            *dout = -1;
            if (first_err == ESP_OK && err != PLATFORM_ERR_STORAGE_NOT_FOUND) {
                ESP_LOGE(TAG, "nvs_storage_get_i2s_pins: failed to read i2s_dout (err=%d)", err);
                first_err = err;
            }
        }
    }
    nvs_storage_close(h);
    return first_err;
}

esp_err_t nvs_storage_set_i2s_pins(int bclk, int word_select, int din, int dout)
{
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
    	return err;
    }
    err = nvs_storage_set_i32(h, "i2s_bclk", bclk);
    if (err == ESP_OK) {
    	err = nvs_storage_set_i32(h, "i2s_ws", word_select);
    }
    if (err == ESP_OK) {
    	err = nvs_storage_set_i32(h, "i2s_din", din);
    }
    if (err == ESP_OK) {
    	err = nvs_storage_set_i32(h, "i2s_dout", dout);
    }
    if (err == ESP_OK) {
    	err = nvs_storage_commit(h);
    }
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_get_device_name(char* buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
    	return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READONLY, &h);
    if (err != ESP_OK) {
    	return err;
    }
    size_t required = buf_len;
    err = nvs_storage_get_str(h, "device_name", buf, &required);
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_set_device_name(const char* name)
{
    if (!name) {
    	return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
    	return err;
    }
    err = nvs_storage_set_str(h, "device_name", name);
    if (err == ESP_OK) {
    	err = nvs_storage_commit(h);
    }
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_get_default_pin(char* buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
    	return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READONLY, &h);
    if (err != ESP_OK) {
    	return err;
    }
    size_t required = buf_len;
    err = nvs_storage_get_str(h, "default_pin", buf, &required);
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_set_default_pin(const char* pin)
{
    if (!pin) {
    	return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
    	return err;
    }
    err = nvs_storage_set_str(h, "default_pin", pin);
    if (err == ESP_OK) {
    	err = nvs_storage_commit(h);
    }
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_get_audio_autostart(uint8_t* autostart)
{
    if (!autostart) {
    	return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READONLY, &h);
    if (err != ESP_OK) {
    	return err;
    }
    int32_t int32_value = 0;
    err = nvs_storage_get_i32(h, "audio_autostart", &int32_value);
    if (err == ESP_OK) {
        *autostart = (int32_value != 0) ? 1 : 0;
    }
    nvs_storage_close(h);
    /* If not found, caller should default to enabled (true) */
    return err;
}

esp_err_t nvs_storage_set_audio_autostart(uint8_t autostart)
{
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
    	return err;
    }
    int32_t int32_value = autostart ? 1 : 0;
    err = nvs_storage_set_i32(h, "audio_autostart", int32_value);
    if (err == ESP_OK) {
    	err = nvs_storage_commit(h);
    }
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_get_hfp_codec_pref(uint8_t* pref)
{
    if (!pref) {
        return ESP_ERR_INVALID_ARG;
    }
    /* "Never stored" is one answer for the caller, whether the key or the
     * whole namespace is missing (a board that has never saved anything). */
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READONLY, &h);
    if (err != ESP_OK) {
        return err == PLATFORM_ERR_STORAGE_NOT_FOUND ? ESP_ERR_NOT_FOUND : err;
    }
    int32_t int32_value = 0;
    err = nvs_storage_get_i32(h, "hfp_codec", &int32_value);
    if (err == PLATFORM_ERR_STORAGE_NOT_FOUND) {
        err = ESP_ERR_NOT_FOUND;
    } else if (err == ESP_OK) {
        if (int32_value < 0 || int32_value > UINT8_MAX) {
            err = ESP_ERR_INVALID_STATE;
        } else {
            *pref = (uint8_t)int32_value;
        }
    }
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_set_hfp_codec_pref(uint8_t pref)
{
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_storage_set_i32(h, "hfp_codec", (int32_t)pref);
    if (err == ESP_OK) {
        err = nvs_storage_commit(h);
    }
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_get_last_connected_mac(char* buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    size_t required = buf_len;
    err = nvs_storage_get_str(h, "last_mac", buf, &required);
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_set_last_connected_mac(const char* mac)
{
    if (!mac || mac[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_storage_set_str(h, "last_mac", mac);
    if (err == ESP_OK) {
        err = nvs_storage_commit(h);
    }
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_clear_last_connected_mac(void)
{
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_storage_erase_key(h, "last_mac");
    if (err == PLATFORM_ERR_STORAGE_NOT_FOUND) {
        err = ESP_OK;  /* Already absent — treat as success */
    }
    if (err == ESP_OK) {
        err = nvs_storage_commit(h);
    }
    nvs_storage_close(h);
    return err;
}

// Simple paired devices persistence: store count and entries by index
#define PAIRED_COUNT_KEY "paired_count"
#define PAIRED_MAC_KEY_FMT "paired_mac_%d"
#define PAIRED_NAME_KEY_FMT "paired_name_%d"

// Helpers to parse and format MAC addresses
static bool parse_mac_str(const char* str, uint8_t out[6]) {
    if (!str || !out) {
        return false;
    }

    /* Accept either colon-delimited or contiguous hex. */
    if (parse_mac_bytes(str, out)) {
        return true;
    }

    if (strlen(str) == 12) {
        return parse_mac_bytes(str, out);
    }

    return false;
}

static void format_mac_str(const uint8_t mac[6], char* buf, size_t buf_len) {
    if (!mac || !buf || buf_len < 18) {
        if (buf && buf_len>0) {
            buf[0]='\0';
        }
        return;
    }
    safe_snprintf(buf, buf_len, "%02x:%02x:%02x:%02x:%02x:%02x",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

esp_err_t nvs_storage_get_paired_count(int* count)
{
    if (!count) {
    	return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READONLY, &h);
    if (err != ESP_OK) {
    	return err;
    }
    int32_t device_count = 0;
    err = nvs_storage_get_i32(h, PAIRED_COUNT_KEY, &device_count);
    nvs_storage_close(h);
    if (err == ESP_OK) {
        *count = (int)device_count;
        return ESP_OK;
    }
    *count = 0;
    return ESP_ERR_NOT_FOUND;
}

esp_err_t nvs_storage_get_paired_device_by_index(int index, char* mac, size_t mac_len, char* name, size_t name_len)
{
    if (index < 0 || mac == NULL || mac_len == 0) {
    	return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READONLY, &h);
    if (err != ESP_OK) {
    	return err;
    }
    char key[32];
    safe_snprintf(key, sizeof(key), PAIRED_MAC_KEY_FMT, index);
    // Read blob
    size_t required = 0;
    err = nvs_storage_get_blob(h, key, NULL, &required);
    if (err != ESP_OK || required != 6) {
        nvs_storage_close(h);
        return ESP_ERR_NOT_FOUND;
    }
    uint8_t mac_bin[6];
    err = nvs_storage_get_blob(h, key, mac_bin, &required);
    if (err != ESP_OK) { nvs_storage_close(h); return err; }
    // format into mac string
    format_mac_str(mac_bin, mac, mac_len);
    if (name && name_len > 0) {
    safe_snprintf(key, sizeof(key), PAIRED_NAME_KEY_FMT, index);
        size_t nreq = name_len;
        if (nvs_storage_get_str(h, key, name, &nreq) != ESP_OK) {
            name[0] = '\0';
        }
    }
    nvs_storage_close(h);
    return ESP_OK;
}

esp_err_t nvs_storage_add_paired_device(const char* mac, const char* name)
{
    if (!mac) {
    	return ESP_ERR_INVALID_ARG;
    }
    uint8_t mac_bin[6];
    if (!parse_mac_str(mac, mac_bin)) {
    	return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
    	return err;
    }
    int32_t device_count = 0;
    err = nvs_storage_get_i32(h, PAIRED_COUNT_KEY, &device_count);
    if (err != ESP_OK) {
    	device_count = 0;
    }
    // Check for duplicates (binary compare)
    char key[32];
    for (int i = 0; i < device_count; i++) {
        safe_snprintf(key, sizeof(key), PAIRED_MAC_KEY_FMT, i);
        size_t req = 0;
        if (nvs_storage_get_blob(h, key, NULL, &req) == ESP_OK && req == 6) {
            uint8_t stored[6];
            if (nvs_storage_get_blob(h, key, stored, &req) == ESP_OK) {
                if (memcmp(stored, mac_bin, 6) == 0) {
                    nvs_storage_close(h);
                    return ESP_OK; // duplicate
                }
            }
        }
    }
    /* Write MAC blob first.  Fail-fast: do not touch the count until both the
     * blob and optional name are confirmed written, so a partial failure never
     * leaves a phantom entry in the list. */
    safe_snprintf(key, sizeof(key), PAIRED_MAC_KEY_FMT, device_count);
    err = nvs_storage_set_blob(h, key, mac_bin, 6);
    if (err != ESP_OK) {
        nvs_storage_close(h);
        return err;
    }
    if (name) {
        safe_snprintf(key, sizeof(key), PAIRED_NAME_KEY_FMT, device_count);
        err = nvs_storage_set_str(h, key, name);
        if (err != ESP_OK) {
            nvs_storage_close(h);
            return err;
        }
    }
    /* Both data writes succeeded — now bump and persist the count. */
    err = nvs_storage_set_i32(h, PAIRED_COUNT_KEY, device_count + 1);
    if (err != ESP_OK) {
        nvs_storage_close(h);
        return err;
    }
    err = nvs_storage_commit(h);
    nvs_storage_close(h);
    return err;
}

esp_err_t nvs_storage_remove_paired_device(const char* mac)
{
    if (!mac) {
    	return ESP_ERR_INVALID_ARG;
    }
    uint8_t mac_bin[6];
    if (!parse_mac_str(mac, mac_bin)) {
    	return ESP_ERR_INVALID_ARG;
    }
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
    	return err;
    }
    int32_t device_count = 0;
    err = nvs_storage_get_i32(h, PAIRED_COUNT_KEY, &device_count);
    if (err != ESP_OK || device_count <= 0) { nvs_storage_close(h); return ESP_ERR_NOT_FOUND; }
    int found = -1;
    char key[32];
    for (int i = 0; i < device_count; i++) {
        safe_snprintf(key, sizeof(key), PAIRED_MAC_KEY_FMT, i);
        size_t req = 0;
        if (nvs_storage_get_blob(h, key, NULL, &req) == ESP_OK && req == 6) {
            uint8_t stored[6];
            if (nvs_storage_get_blob(h, key, stored, &req) == ESP_OK) {
                if (memcmp(stored, mac_bin, 6) == 0) { found = i; break; }
            }
        }
    }
    if (found < 0) { nvs_storage_close(h); return ESP_ERR_NOT_FOUND; }
    // Shift remaining entries down
    for (int i = found; i < device_count - 1; i++) {
        uint8_t src_mac[6];
        char src_name[64];
        safe_snprintf(key, sizeof(key), PAIRED_MAC_KEY_FMT, i+1);
        size_t req = 0;
        if (nvs_storage_get_blob(h, key, NULL, &req) != ESP_OK || req != 6) {
            // erase dest
            safe_snprintf(key, sizeof(key), PAIRED_MAC_KEY_FMT, i);
            nvs_storage_erase_key(h, key);
        } else {
            if (nvs_storage_get_blob(h, key, src_mac, &req) != ESP_OK) { safe_memset(src_mac, sizeof(src_mac), 0, 6); }
            safe_snprintf(key, sizeof(key), PAIRED_MAC_KEY_FMT, i);
            nvs_storage_set_blob(h, key, src_mac, 6);
        }
        safe_snprintf(key, sizeof(key), PAIRED_NAME_KEY_FMT, i+1);
        req = sizeof(src_name);
        if (nvs_storage_get_str(h, key, src_name, &req) != ESP_OK) {
            safe_snprintf(key, sizeof(key), PAIRED_NAME_KEY_FMT, i);
            nvs_storage_erase_key(h, key);
        } else {
            safe_snprintf(key, sizeof(key), PAIRED_NAME_KEY_FMT, i);
            nvs_storage_set_str(h, key, src_name);
        }
    }
    // Erase last
    safe_snprintf(key, sizeof(key), PAIRED_MAC_KEY_FMT, (int)(device_count-1));
    nvs_storage_erase_key(h, key);
    safe_snprintf(key, sizeof(key), PAIRED_NAME_KEY_FMT, (int)(device_count-1));
    nvs_storage_erase_key(h, key);
    device_count--;
    nvs_storage_set_i32(h, PAIRED_COUNT_KEY, device_count);
    if (device_count == 0) {
    	nvs_storage_erase_key(h, PAIRED_COUNT_KEY);
    }
    err = nvs_storage_commit(h);
    if (err != ESP_OK) {
        nvs_storage_close(h);
        return err;
    }
    nvs_storage_close(h);
    return ESP_OK;
}

esp_err_t nvs_storage_clear_paired_devices(void)
{
    platform_storage_handle_t h;
    esp_err_t err = nvs_storage_open(NVS_NAMESPACE, PLATFORM_STORAGE_READWRITE, &h);
    if (err != ESP_OK) {
    	return err;
    }
    int32_t device_count = 0;
    if (nvs_storage_get_i32(h, PAIRED_COUNT_KEY, &device_count) == ESP_OK) {
        char key[32];
        for (int i = 0; i < device_count; i++) {
            safe_snprintf(key, sizeof(key), PAIRED_MAC_KEY_FMT, i);
            nvs_storage_erase_key(h, key);
            safe_snprintf(key, sizeof(key), PAIRED_NAME_KEY_FMT, i);
            nvs_storage_erase_key(h, key);
        }
        nvs_storage_erase_key(h, PAIRED_COUNT_KEY);
    }
    err = nvs_storage_commit(h);
    if (err != ESP_OK) {
        nvs_storage_close(h);
        return err;
    }
    nvs_storage_close(h);
    return ESP_OK;
}
