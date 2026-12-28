/*
 * Role of a new ACL link: asked for when an incoming one is accepted, kept
 * when this device opens it.
 *
 * Incoming links.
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
 * Some peers cannot take the change even on a lone link: a Realtek computer's
 * link was dead every time (3 of 3) and it could not connect at all; as
 * peripheral it connects at once. Nothing about a peer tells this beforehand,
 * so it is learned: after one dead link that peer is accepted as peripheral
 * until the next restart (bt_link_accept_note_closed()).
 *
 * Bluedroid's own wish is not used: it follows a "desired role" that
 * bta_dm_adjust_roles() puts back to peripheral every time a profile connects
 * or disconnects.
 *
 * Links this device opens. It is central on those unless its request offers a
 * role switch and the peer takes it, as BlueZ does. Bluedroid has a setting
 * for the offer (L2CA_SetDesireRole), but turns the offer on again whenever a
 * music stream closes, so that only the first link after a boot was safe. The
 * request is therefore changed where it is sent: never an offer.
 *
 * The role is not changed afterwards; see bt_link_role.c.
 *
 * Both at once. When this device pages a peer and the peer connects in at the
 * same moment, the incoming link comes up and the controller goes on paging.
 * The page then fails, and Bluedroid applies that failure to the link that is
 * up: it forgets it, while the controller and the peer keep it. With a profile
 * open that closed the profile (bt_link_drop_forgotten_acl() cleans up); with
 * the music connection still being opened nothing was reported at all, and the
 * board stayed in "connecting" for good (LG headset coming back into range).
 * The failure of a page to a peer whose link is up is therefore not passed on.
 *
 * The linker's --wrap (see CMakeLists.txt) routes Bluedroid's calls of
 * btsnd_hcic_accept_conn() and btsnd_hcic_create_conn() here, and the reports
 * of links to btm_acl_connected(), on Bluedroid's own task.
 */
#include "bt_real_stack.h"

#if BT_MANAGER_REAL_STACK && !defined(UNIT_TEST)
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bt_link_role.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "platform_timing.h"
#include "bt_manager.h"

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
    const bool failed_before = bt_link_accept_central_failed(bd_addr);
    role = bt_link_accept_role(can_switch, links, paging, failed_before);
    bt_link_accept_note(bd_addr, role, (uint32_t)platform_get_time_ms());
    ESP_LOGI("BT_LINK_ROLE",
             "incoming link: accepting as %s (peer can switch %d, %u links "
             "up, paging %d, failed as central before %d)",
             role == BT_LINK_ACCEPT_CENTRAL ? "central" : "peripheral",
             (int)can_switch, links, (int)paging, (int)failed_before);
#endif
    bt_connection_manager_note_incoming_link(bd_addr, true);
    return __real_btsnd_hcic_accept_conn(bd_addr, role);
}

/* stack/hcimsgs.h */
bool __real_btsnd_hcic_create_conn(uint8_t *dest, uint16_t packet_types,
                                   uint8_t page_scan_rep_mode,
                                   uint8_t page_scan_mode,
                                   uint16_t clock_offset,
                                   uint8_t allow_switch);

bool __wrap_btsnd_hcic_create_conn(uint8_t *dest, uint16_t packet_types,
                                   uint8_t page_scan_rep_mode,
                                   uint8_t page_scan_mode,
                                   uint16_t clock_offset,
                                   uint8_t allow_switch)
{
#if ESP_IDF_VERSION_MAJOR == 6 && ESP_IDF_VERSION_MINOR == 1
    allow_switch = 0U;   /* HCI_CR_CONN_NOT_ALLOW_SWITCH */
#endif
    return __real_btsnd_hcic_create_conn(dest, packet_types,
                                         page_scan_rep_mode, page_scan_mode,
                                         clock_offset, allow_switch);
}

/* stack/acl_hci_link_interface.h, stack/btm_api.h */
void __real_btm_acl_connected(uint8_t *bda, uint16_t handle, uint8_t link_type,
                              uint8_t enc_mode, uint8_t status);
extern uint8_t BTM_IsAclConnectionUp(uint8_t *remote_bda, uint8_t transport);
#define LINK_TYPE_ACL 1U             /* HCI_LINK_TYPE_ACL */
#define TRANSPORT_BR_EDR 1U          /* BT_TRANSPORT_BR_EDR */

void __wrap_btm_acl_connected(uint8_t *bda, uint16_t handle, uint8_t link_type,
                              uint8_t enc_mode, uint8_t status)
{
#if ESP_IDF_VERSION_MAJOR == 6 && ESP_IDF_VERSION_MINOR == 1
    if (link_type == LINK_TYPE_ACL && status != 0U &&
        BTM_IsAclConnectionUp(bda, TRANSPORT_BR_EDR) != 0U) {
        ESP_LOGW("BT_LINK_ROLE",
                 "our page to a peer that connected in meanwhile ended "
                 "(status 0x%x): its link stays", (unsigned)status);
        return;
    }
#endif
    __real_btm_acl_connected(bda, handle, link_type, enc_mode, status);
}

#endif
