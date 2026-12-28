#include "bt_events_gap.h"

#include "bt_link_role.h"
#include "bt_manager.h"
#include "esp_log.h"
#include "platform_timing.h"

/* HCI "connection timeout" as the GAP events report it. */
#define ACL_LOST ((esp_bt_status_t)(ESP_BT_STATUS_BASE_FOR_HCI_ERR + 0x08))

/* A link that ended, or never came up. */
static void note_accepted_link_closed(const uint8_t *bda,
                                      esp_bt_status_t reason)
{
    if (bt_link_accept_note_closed(bda, (uint32_t)platform_get_time_ms(),
                                   reason == ACL_LOST)) {
        ESP_LOGW("BT_LINK_ROLE", "link was dead with this device as central: "
                 "accepting this peer as peripheral from now on");
    }
}

/* ACL links coming and going. Compiled for host tests too, so the routing
 * they exercise is the routing the device runs. */
static void handle_acl_event(esp_bt_gap_cb_event_t event,
                             esp_bt_gap_cb_param_t *param)
{
    if (param == NULL) return;
    if (event == ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT) {
        if (param->acl_conn_cmpl_stat.stat != ESP_BT_STATUS_SUCCESS) {
            note_accepted_link_closed(param->acl_conn_cmpl_stat.bda,
                                      param->acl_conn_cmpl_stat.stat);
            bt_connection_manager_note_incoming_link(
                param->acl_conn_cmpl_stat.bda, false);
            return;
        }
        /* A new link: nothing remembered for an earlier one applies. */
        bt_link_note_acl_changed(param->acl_conn_cmpl_stat.bda);
        bt_link_acl_note_up(param->acl_conn_cmpl_stat.bda,
                            param->acl_conn_cmpl_stat.handle);
        bt_connection_manager_note_acl_connected(
            param->acl_conn_cmpl_stat.bda);
        bt_connection_manager_note_incoming_link(
            param->acl_conn_cmpl_stat.bda, false);
    } else if (event == ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT) {
        bt_link_note_acl_changed(param->acl_disconn_cmpl_stat.bda);
        bt_link_acl_note_down(param->acl_disconn_cmpl_stat.bda);
        note_accepted_link_closed(param->acl_disconn_cmpl_stat.bda,
                                  param->acl_disconn_cmpl_stat.reason);
        bt_connection_manager_note_acl_disconnected(
            param->acl_disconn_cmpl_stat.bda);
    } else if (event == ESP_BT_GAP_MODE_CHG_EVT) {
        bt_link_note_mode(param->mode_chg.bda,
                          param->mode_chg.mode == ESP_BT_PM_MD_SNIFF);
    }
}

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "bt_pairing_store.h"
#include "bt_scan.h"
#include "bt_manager.h"

#define TAG "BT_EVT_GAP"

// GAP callback for Bluetooth events
void bt_events_gap_callback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param) {
    switch (event) {
        case ESP_BT_GAP_DISC_RES_EVT: {
            // Device discovery result
            bt_scan_handle_discovery_result(param->disc_res.bda, 
                                            param->disc_res.num_prop,
                                            param->disc_res.prop);
            break;
        }
        
        case ESP_BT_GAP_DISC_STATE_CHANGED_EVT:
            // Discovery state changed
            bt_scan_handle_state_change(param->disc_st_chg.state);
            break;

        case ESP_BT_GAP_READ_REMOTE_NAME_EVT:
            bt_scan_handle_remote_name_evt(param->read_rmt_name.bda,
                                           param->read_rmt_name.stat,
                                           param->read_rmt_name.rmt_name);
            break;
            
        case ESP_BT_GAP_PIN_REQ_EVT: {
            // Remote device is requesting a PIN code (legacy pairing)
            bt_pairing_handle_pin_request(param->pin_req.bda);
            break;
        }

        case ESP_BT_GAP_CFM_REQ_EVT: {
            // SSP confirmation request (numeric comparison)
            bt_pairing_handle_ssp_confirm(param->cfm_req.bda, param->cfm_req.num_val);
            break;
        }

        case ESP_BT_GAP_AUTH_CMPL_EVT: {
            // Authentication complete (pairing result)
            bt_pairing_handle_auth_complete(param->auth_cmpl.bda, param->auth_cmpl.stat);
            break;
        }

        case ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT:
        case ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT:
        case ESP_BT_GAP_MODE_CHG_EVT:
            handle_acl_event(event, param);
            break;

        default:
            break;
    }
}

#elif defined(UNIT_TEST)

// Unit tests: only the ACL routing above; the rest needs the stack
void bt_events_gap_callback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param) {
    if (event == ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT ||
        event == ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT ||
        event == ESP_BT_GAP_MODE_CHG_EVT) {
        handle_acl_event(event, param);
    }
}

#endif // ESP_PLATFORM
