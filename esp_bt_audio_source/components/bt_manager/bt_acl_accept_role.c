/*
 * Role asked for when an incoming ACL link is accepted.
 *
 * Bluedroid (l2c_link_hci_conn_req) accepts an incoming link as peripheral
 * only while it has no other link block in use. With a headset connected, or
 * while it is paging one, it accepts with a switch to central. On this
 * controller that switch leaves the new link dead: the peer's first request
 * goes unanswered and the peer drops the link 30 s later (HCI reason 0x22,
 * LMP response timeout). The link that was already up suffers too; a healthy
 * headset was disconnected with reason 0x24 about 10 s after a second device
 * linked up this way. Seen with a Realtek peer joining and an Intel peer
 * already connected.
 *
 * Accepted without the switch, the same second device is served or refused
 * cleanly and the first link is untouched. A2DP still asks for the central
 * role once the link is up (bt_link_role.c), which works.
 *
 * The linker's --wrap (see CMakeLists.txt) routes Bluedroid's two calls of
 * btsnd_hcic_accept_conn() here.
 */
#if defined(ESP_PLATFORM) && !defined(UNIT_TEST)
#include <stdbool.h>
#include <stdint.h>
#include "sdkconfig.h"
#include "esp_idf_version.h"

#if defined(CONFIG_BT_ENABLED) && !defined(CONFIG_APP_NO_BLOBS)

/* stack/hcidefs.h */
#define ACCEPT_ROLE_PERIPHERAL 0x01U

/* stack/hcimsgs.h: BOOLEAN btsnd_hcic_accept_conn(BD_ADDR bd_addr, UINT8 role) */
bool __real_btsnd_hcic_accept_conn(uint8_t *bd_addr, uint8_t role);

bool __wrap_btsnd_hcic_accept_conn(uint8_t *bd_addr, uint8_t role)
{
/* The reasoning above was checked against the sources of this release only;
 * another one gets Bluedroid's own choice until someone has looked again. */
#if ESP_IDF_VERSION_MAJOR == 6 && ESP_IDF_VERSION_MINOR == 1
    role = ACCEPT_ROLE_PERIPHERAL;
#endif
    return __real_btsnd_hcic_accept_conn(bd_addr, role);
}

#endif
#endif
