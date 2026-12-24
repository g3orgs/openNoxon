#ifndef OPENNOXON_HTTP_SERVER_H
#define OPENNOXON_HTTP_SERVER_H

#include <stddef.h>
#include "debug.h"

/* Static HTML in the current device language, also used by the simulator. */
const char *nx_web_recovery_page(void);

/* Start the single IPv4 listener on the default Ethernet netif after
 * nx_net_init. The page remains valid for the lifetime of the listener.
 * changed is an optional event-loop notification and must not reenter lwIP. */
int nx_web_http_start(const char *html, size_t size,
                      void (*changed)(void *), void *context);

/* Optional read-only counters from the event loop. This callback must not reenter lwIP. */
void nx_web_http_set_debug(void (*snapshot)(void *, struct nx_web_debug *));

#endif
