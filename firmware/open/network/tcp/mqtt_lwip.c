/* Compile the pinned lwIP 2.2.1 client with a platform-specific TCP close.
 * The upstream MQTT close clears rx, tx and error callbacks. Also detach
 * polling so a TCP connection finishing after reconnect cannot refer to
 * the reused MQTT client. The build supplies src/apps/mqtt on the path. */
#include "lwip/altcp.h"

#if LWIP_ALTCP
#error The openNoxon MQTT client uses lwIP raw TCP.
#endif

static err_t mqtt_tcp_close(struct tcp_pcb *pcb)
{
    tcp_poll(pcb, NULL, 0);
    tcp_arg(pcb, NULL);
    return tcp_close(pcb);
}

#undef altcp_close
#define altcp_close mqtt_tcp_close
#include <mqtt.c>
