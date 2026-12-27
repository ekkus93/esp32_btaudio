/*
 * Role asked for when an incoming ACL link is accepted.
 *
 * With nothing else going on, central: the switch is part of the connection
 * setup and the peer answers it. Calls are more dependable that way. Measured
 * with one BlueZ peer, mSBC: 0.0-0.1% of call packets lost as central; as
 * peripheral anything from 0.0-1.4% to all of them, the bad state lasting
 * until the peer's adapter was restarted.
 *
 * With another link up, or while one is being opened, peripheral. Bluedroid
 * (l2c_link_hci_conn_req) would ask for central there too, and on this
 * controller that switch leaves the new link dead: the peer's first request
 * goes unanswered and the peer drops the link 30 s later (HCI reason 0x22,
 * LMP response timeout). The link that was already up suffers too; a healthy
 * headset was disconnected with reason 0x24 about 10 s after a second device
 * linked up this way. Seen with a Realtek peer joining and an Intel peer
 * already connected. Accepted without the switch, the same second device is
 * served or refused cleanly and the first link is untouched.
 *
 * Bluedroid's own wish is not used: it follows a "desired role" that
 * bta_dm_adjust_roles() puts back to peripheral every time a profile connects
 * or disconnects.
 *
 * The role is not changed afterwards; see bt_link_role.c.
 *
 * The linker's --wrap (see CMakeLists.txt) routes Bluedroid's two calls of
 * btsnd_hcic_accept_conn() here, on Bluedroid's own task.
 */
#include "bt_real_stack.h"

#if BT_MANAGER_REAL_STACK && !defined(UNIT_TEST)
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bt_link_role.h"
#include "esp_idf_version.h"
#include "esp_log.h"

/* stack/hcimsgs.h: BOOLEAN btsnd_hcic_accept_conn(BD_ADDR bd_addr, UINT8 role) */
bool __real_btsnd_hcic_accept_conn(uint8_t *bd_addr, uint8_t role);

#if ESP_IDF_VERSION_MAJOR == 6 && ESP_IDF_VERSION_MINOR == 1
/* stack/btm_api.h, btm/include/btm_int.h, l2cap/include/l2c_int.h */
extern uint16_t BTM_GetNumAclLinks(void);
extern uint8_t btm_dev_support_switch(uint8_t *bd_addr);
extern void *l2cu_find_lcb_by_state(int state);
#define LINK_CONNECT_HOLDING 1       /* LST_CONNECT_HOLDING */
#define LINK_CONNECTING_WAIT_SWITCH 2
#define LINK_CONNECTING 3            /* also a page to this same peer */
#endif

bool __wrap_btsnd_hcic_accept_conn(uint8_t *bd_addr, uint8_t role)
{
/* The reasoning above was checked against the sources of this release only;
 * another one gets Bluedroid's own choice until someone has looked again. */
#if ESP_IDF_VERSION_MAJOR == 6 && ESP_IDF_VERSION_MINOR == 1
    const bool paging =
        l2cu_find_lcb_by_state(LINK_CONNECT_HOLDING) != NULL ||
        l2cu_find_lcb_by_state(LINK_CONNECTING_WAIT_SWITCH) != NULL ||
        l2cu_find_lcb_by_state(LINK_CONNECTING) != NULL;
    const unsigned links = BTM_GetNumAclLinks();
    const bool can_switch = btm_dev_support_switch(bd_addr) != 0U;
    role = bt_link_accept_role(can_switch, links, paging);
    ESP_LOGI("BT_LINK_ROLE",
             "incoming link: accepting as %s (peer can switch %d, %u links "
             "up, paging %d)",
             role == BT_LINK_ACCEPT_CENTRAL ? "central" : "peripheral",
             (int)can_switch, links, (int)paging);
#endif
    return __real_btsnd_hcic_accept_conn(bd_addr, role);
}

#endif
