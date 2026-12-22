#include "port.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/pbuf.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"

enum { ETH_HEADER_NO_PAD = 14, ETH_MIN_NO_FCS = 60 };
static struct nx_lwip_time runtime;

u32_t sys_now(void)
{
    return runtime.millis(runtime.context);
}

uint32_t nx_lwip_random(void)
{
    return runtime.random(runtime.context);
}

int nx_lwip_start(const struct nx_lwip_time *time)
{
    if (runtime.millis || !time || !time->millis || !time->random) return 0;
    runtime = *time;
    lwip_init();
    return 1;
}

void nx_lwip_run(void)
{
    if (runtime.millis) sys_check_timeouts();
}

static err_t wire_output(struct netif *netif, struct pbuf *p)
{
    struct nx_lwip_ethernet *interface = netif->state;
    if (p->tot_len < ETH_HEADER_NO_PAD + ETH_PAD_SIZE) return ERR_VAL;
    u16_t size = (u16_t)(p->tot_len - ETH_PAD_SIZE);
    if (size > NX_LWIP_FRAME_MAX || !netif_is_link_up(netif)) return ERR_IF;
    if (pbuf_copy_partial(p, interface->tx, size, ETH_PAD_SIZE) != size) return ERR_BUF;
    for (; size < ETH_MIN_NO_FCS; ++size) interface->tx[size] = 0;
    return interface->transmit(interface->context, interface->tx, size) ? ERR_OK : ERR_MEM;
}

static err_t ethernet_init(struct netif *netif)
{
    const struct nx_lwip_ethernet *interface = netif->state;
    netif->name[0] = 'n';
    netif->name[1] = 'x';
    netif->mtu = 1500;
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    netif->output = etharp_output;
    netif->linkoutput = wire_output;
    netif->hwaddr_len = sizeof interface->mac;
    for (unsigned i = 0; i < sizeof interface->mac; ++i) netif->hwaddr[i] = interface->mac[i];
    return ERR_OK;
}

static void ipv4_values(const struct nx_lwip_ipv4 *config, ip4_addr_t *address,
                        ip4_addr_t *mask, ip4_addr_t *gateway)
{
    const uint8_t *a = config->address;
    const uint8_t *m = config->mask;
    const uint8_t *g = config->gateway;
    IP4_ADDR(address, a[0], a[1], a[2], a[3]);
    IP4_ADDR(mask, m[0], m[1], m[2], m[3]);
    IP4_ADDR(gateway, g[0], g[1], g[2], g[3]);
}

int nx_lwip_attach(struct nx_lwip_ethernet *interface, const uint8_t mac[6],
                   const struct nx_lwip_ipv4 *ip, nx_lwip_transmit send, void *context)
{
    if (!runtime.millis || !interface || interface->attached || !mac || !ip || !send ||
        (mac[0] & 1u)) return 0;
    uint8_t any = 0;
    for (unsigned i = 0; i < sizeof interface->mac; ++i) any |= mac[i];
    if (!any) return 0;
    for (unsigned i = 0; i < sizeof interface->mac; ++i) interface->mac[i] = mac[i];
    interface->transmit = send;
    interface->context = context;
    ip4_addr_t address, mask, gateway;
    ipv4_values(ip, &address, &mask, &gateway);
    if (!netif_add(&interface->netif, &address, &mask, &gateway, interface,
                   ethernet_init, ethernet_input)) return 0;
    interface->attached = 1;
    netif_set_up(&interface->netif);
    return 1;
}

void nx_lwip_link(struct nx_lwip_ethernet *interface, int up)
{
    if (!interface || !interface->attached) return;
    if (up) netif_set_link_up(&interface->netif);
    else netif_set_link_down(&interface->netif);
}

void nx_lwip_set_ipv4(struct nx_lwip_ethernet *interface, const struct nx_lwip_ipv4 *ip)
{
    if (!interface || !interface->attached || !ip) return;
    ip4_addr_t address, mask, gateway;
    ipv4_values(ip, &address, &mask, &gateway);
    netif_set_addr(&interface->netif, &address, &mask, &gateway);
}

err_t nx_lwip_receive(struct nx_lwip_ethernet *interface, const uint8_t *frame, size_t size)
{
    if (!interface || !interface->attached || !frame ||
        size <= ETH_HEADER_NO_PAD || size > NX_LWIP_FRAME_MAX) return ERR_ARG;
    if (!netif_is_link_up(&interface->netif)) return ERR_IF;
    struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)(size + ETH_PAD_SIZE), PBUF_POOL);
    if (!p) return ERR_MEM;
    const uint8_t padding[ETH_PAD_SIZE] = {0};
    err_t error = pbuf_take_at(p, padding, ETH_PAD_SIZE, 0);
    if (error == ERR_OK) error = pbuf_take_at(p, frame, (u16_t)size, ETH_PAD_SIZE);
    if (error == ERR_OK) error = interface->netif.input(p, &interface->netif);
    if (error != ERR_OK) pbuf_free(p);
    return error;
}
