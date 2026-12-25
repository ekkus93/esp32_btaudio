#ifndef BT_LINK_ROLE_H
#define BT_LINK_ROLE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef ESP_PLATFORM
/* Ask for the ACL central role on the link to remote_bda (6-byte address) if
 * this device is currently the peripheral. No-op when already central or when
 * there is no link. tag names the caller in the log line. */
void bt_link_request_central_role(const uint8_t *remote_bda, const char *tag);

/* Allow or block ACL sniff mode on the link to remote_bda. Block it while a
 * SCO/eSCO audio link is open: sniff costs one call packet per sniff
 * interval (see bt_link_role.c). */
void bt_link_set_sniff_allowed(const uint8_t *remote_bda, bool allowed,
                               const char *tag);
#else
static inline void bt_link_set_sniff_allowed(const uint8_t *remote_bda,
                                             bool allowed, const char *tag)
{
    (void)remote_bda;
    (void)allowed;
    (void)tag;
}

static inline void bt_link_request_central_role(const uint8_t *remote_bda,
                                                const char *tag)
{
    (void)remote_bda;
    (void)tag;
}
#endif

#ifdef __cplusplus
}
#endif

#endif /* BT_LINK_ROLE_H */
