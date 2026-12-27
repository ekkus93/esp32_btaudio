#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "esp_bt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Discovery state enum */
typedef enum {
    ESP_BT_GAP_DISCOVERY_STOPPED = 0,
    ESP_BT_GAP_DISCOVERY_STARTED,
} esp_bt_gap_discovery_state_t;

/* Inquiry mode enum */
typedef enum {
    ESP_BT_INQ_MODE_GENERAL_INQUIRY = 0,
    ESP_BT_INQ_MODE_LIMITED_INQUIRY,
} esp_bt_inq_mode_t;

/* Inquiry duration bounds — mirror ESP-IDF's esp_gap_bt_api.h so the mock
 * can enforce the same range check the real esp_bt_gap_start_discovery()
 * does (out-of-range inq_len -> ESP_ERR_INVALID_ARG). */
#define ESP_BT_GAP_MIN_INQ_LEN (0x01)
#define ESP_BT_GAP_MAX_INQ_LEN (0x30)

/* Device property type enum */
typedef enum {
    ESP_BT_GAP_DEV_PROP_BDNAME = 0,
    ESP_BT_GAP_DEV_PROP_COD,
    ESP_BT_GAP_DEV_PROP_RSSI,
    ESP_BT_GAP_DEV_PROP_EIR,
} esp_bt_gap_dev_prop_type_t;

/* GAP event types */
typedef enum {
    ESP_BT_GAP_DISC_RES_EVT = 0,                    /*!< Device discovery result event */
    ESP_BT_GAP_DISC_STATE_CHANGED_EVT,              /*!< Discovery state changed event */
    ESP_BT_GAP_PIN_REQ_EVT,                          /*!< PIN code request */
    ESP_BT_GAP_CFM_REQ_EVT,                          /*!< SSP confirmation request */
    ESP_BT_GAP_AUTH_CMPL_EVT,                        /*!< Authentication complete */
    ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT,               /*!< ACL connection complete */
    ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT,            /*!< ACL disconnection complete */
    ESP_BT_GAP_MODE_CHG_EVT,                         /*!< power mode change */
    ESP_BT_GAP_EVT_MAX,
} esp_bt_gap_cb_event_t;

/* Device property structure */
typedef struct {
    esp_bt_gap_dev_prop_type_t type;
    void *val;
    int len;
} esp_bt_gap_dev_prop_t;

typedef enum {
    ESP_BT_PM_MD_ACTIVE = 0x00,
    ESP_BT_PM_MD_HOLD = 0x01,
    ESP_BT_PM_MD_SNIFF = 0x02,
    ESP_BT_PM_MD_PARK = 0x03,
} esp_bt_pm_mode_t;

typedef union {
    uint8_t dummy;
    struct {
        esp_bt_status_t stat;
        uint16_t handle;
        esp_bd_addr_t bda;
    } acl_conn_cmpl_stat;
    struct {
        esp_bt_status_t reason;
        uint16_t handle;
        esp_bd_addr_t bda;
    } acl_disconn_cmpl_stat;
    struct mode_chg_param {
        esp_bd_addr_t bda;
        esp_bt_pm_mode_t mode;
        uint16_t interval;
    } mode_chg;
} esp_bt_gap_cb_param_t;

/* Forward declaration of callback type */
typedef void (*esp_bt_gap_cb_t)(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param);

/* GAP discovery function declarations */
esp_err_t esp_bt_gap_start_discovery(esp_bt_inq_mode_t mode, uint8_t inq_len, uint8_t num_rsps);
esp_err_t esp_bt_gap_cancel_discovery(void);

/* GAP bond management function declarations */
int esp_bt_gap_get_bond_device_num(void);
esp_err_t esp_bt_gap_get_bond_device_list(int *dev_num, esp_bd_addr_t *dev_list);
esp_err_t esp_bt_gap_remove_bond_device(const esp_bd_addr_t bd_addr);

#ifdef __cplusplus
}
#endif
