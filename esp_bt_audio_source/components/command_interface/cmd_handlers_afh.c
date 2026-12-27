/* AFH: which Bluetooth channels the controller may hop on (see bt_afh.h).
 *
 *   AFH [STATUS]        what is wanted and whether the controller has it
 *   AFH WIFI <26 hex>   strength of Wi-Fi channels 1..13, one byte each
 *                       (0 = nothing heard, else RSSI + 100); the map is
 *                       worked out here
 *   AFH SET <20 hex>    a map outright, channel 0 in bit 0 of the first byte
 *   AFH DEFAULT         all 79 channels again
 */
#include "cmd_handlers.h"

#include <stdio.h>
#include <strings.h>

#include "bt_afh.h"

static const char *source_name(bt_afh_source_t source)
{
    switch (source) {
    case BT_AFH_SOURCE_MAP: return "MAP";
    case BT_AFH_SOURCE_WIFI: return "WIFI";
    case BT_AFH_SOURCE_DEFAULT:
    default: return "DEFAULT";
    }
}

static cmd_status_t send_status(const char *result)
{
    bt_afh_status_t status;
    bt_afh_get_status(&status);
    char map[21];
    bt_afh_map_format(status.map, map);
    char data[160];
    snprintf(data, sizeof(data),
             "SOURCE=%s,CHANNELS=%u,MAP=%s,PENDING=%d,APPLIED=%u,DEFERRED=%u,LAST=%s",
             source_name(status.source), status.channels, map,
             status.pending ? 1 : 0, (unsigned)status.applied,
             (unsigned)status.deferred, esp_err_to_name(status.last_result));
    (void)cmd_send_response("OK", "AFH", result, data);
    return CMD_SUCCESS;
}

static cmd_status_t send_error(const char *reason, const char *detail)
{
    (void)cmd_send_response("ERR", "AFH", reason, detail);
    return CMD_SUCCESS;
}

cmd_status_t cmd_handle_afh(const cmd_context_t *ctx)
{
    if (ctx == NULL) return CMD_ERROR_INVALID_PARAM;
    if (ctx->param_count == 0 ||
        (ctx->param_count == 1 && strcasecmp(ctx->params[0], "STATUS") == 0)) {
        return send_status("STATUS");
    }

    const char *sub = ctx->params[0];
    esp_err_t err;
    if (strcasecmp(sub, "DEFAULT") == 0 && ctx->param_count == 1) {
        err = bt_afh_set_default();
    } else if (strcasecmp(sub, "WIFI") == 0 && ctx->param_count == 2) {
        uint8_t strength[BT_AFH_WIFI_CHANNELS];
        if (!bt_afh_wifi_parse(ctx->params[1], strength)) {
            return send_error("BAD_WIFI",
                              "26 hex digits, each byte 00..64");
        }
        err = bt_afh_set_from_wifi(strength);
    } else if (strcasecmp(sub, "SET") == 0 && ctx->param_count == 2) {
        uint8_t map[BT_AFH_MAP_BYTES];
        if (!bt_afh_map_parse(ctx->params[1], map)) {
            return send_error("BAD_MAP", "20 hex digits");
        }
        if (!bt_afh_map_valid(map)) {
            return send_error("BAD_MAP",
                              "at least 24 channels, bit 79 clear");
        }
        err = bt_afh_set_map(map);
    } else {
        return send_error("USAGE",
                          "AFH [STATUS] | WIFI <26hex> | SET <20hex> | DEFAULT");
    }
    if (err != ESP_OK) return send_error("FAILED", esp_err_to_name(err));
    return send_status("SET");
}
