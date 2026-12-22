#include "dhcp.h"

enum { BOOTP_HEADER = 240, MIN_CAPACITY = 300 };
static const uint8_t cookie[4] = {99, 130, 83, 99};

static void copy(uint8_t *dst, const uint8_t *src, size_t n) {
    for (size_t i = 0; i < n; ++i) dst[i] = src[i];
}

static int equal(const uint8_t *a, const uint8_t *b, size_t len) {
    for (size_t i = 0; i < len; ++i)
        if (a[i] != b[i]) return 0;
    return 1;
}

static uint32_t read32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static void write32(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

static void option(uint8_t *p, size_t *at, uint8_t code, uint8_t n, const uint8_t *bytes) {
    p[(*at)++] = code;
    p[(*at)++] = n;
    copy(p + *at, bytes, n);
    *at += n;
}

static int usable_address(const uint8_t ip[4]) {
    return ip[0] != 0 && ip[0] != 127 && ip[0] < 224;
}

size_t dhcp_initial(uint8_t *p, size_t capacity, uint32_t xid,
                    const uint8_t mac[6], const struct dhcp_lease *offer) {
    if (!p || !mac || capacity < MIN_CAPACITY ||
        (offer && (!usable_address(offer->address) || !usable_address(offer->server))))
        return 0;
    for (size_t i = 0; i < MIN_CAPACITY; ++i) p[i] = 0;
    p[0] = 1;
    p[1] = 1;
    p[2] = 6;
    write32(p + 4, xid);
    p[10] = 128;  /* Broadcast before the address has been applied. */
    copy(p + 28, mac, 6);
    copy(p + 236, cookie, sizeof cookie);

    size_t at = BOOTP_HEADER;
    uint8_t type = offer ? DHCP_REQUEST : DHCP_DISCOVER;
    const uint8_t parameters[] = {1, 3, 6, 51, 54};
    uint8_t client_id[7];
    client_id[0] = 1;
    copy(client_id + 1, mac, 6);
    option(p, &at, 53, 1, &type);
    option(p, &at, 61, sizeof client_id, client_id);
    if (offer) {
        option(p, &at, 50, 4, offer->address);
        option(p, &at, 54, 4, offer->server);
    }
    option(p, &at, 55, sizeof parameters, parameters);
    p[at] = 255;
    return MIN_CAPACITY;
}

static int contiguous_mask(const uint8_t mask[4]) {
    uint32_t inverse = ~read32(mask);
    return inverse != UINT32_MAX && (inverse & (inverse + 1u)) == 0;
}

int dhcp_reply(const uint8_t *p, size_t size, uint32_t xid, const uint8_t mac[6],
               const uint8_t *expected_server, struct dhcp_lease *lease) {
    if (!p || !mac || !lease || size <= BOOTP_HEADER ||
        p[0] != 2 || p[1] != 1 || p[2] != 6 || read32(p + 4) != xid ||
        !equal(p + 28, mac, 6) || !equal(p + 236, cookie, sizeof cookie))
        return 0;

    /* Stage the complete reply before exposing it to the caller. */
    struct dhcp_lease next;
    for (size_t i = 0; i < sizeof next; ++i) ((uint8_t *)&next)[i] = 0;
    copy(next.address, p + 16, 4);
    unsigned seen = 0;
    uint8_t type = 0;
    int ended = 0;
    for (size_t at = BOOTP_HEADER; at < size;) {
        uint8_t code = p[at++];
        if (!code) continue;
        if (code == 255) {
            ended = 1;
            break;
        }
        if (at == size) return 0;
        uint8_t len = p[at++];
        if (len > size - at) return 0;
        const uint8_t *value = p + at;
        at += len;
        unsigned bit = 0;
        switch (code) {
        case 53:
            if (len != 1) return 0;
            type = value[0];
            bit = 1;
            break;
        case 54:
            if (len != 4) return 0;
            copy(next.server, value, 4);
            bit = 2;
            break;
        case 1:
            if (len != 4) return 0;
            copy(next.mask, value, 4);
            bit = 4;
            break;
        case 51:
            if (len != 4) return 0;
            next.seconds = read32(value);
            bit = 8;
            break;
        case 3:
        case 6:
            if (!len || (len % 4) != 0) return 0;
            copy(code == 3 ? next.router : next.dns, value, 4);
            bit = code == 3 ? 16u : 32u;
            break;
        default:
            break;
        }
        if (seen & bit) return 0;
        seen |= bit;
    }

    if (!ended || (seen & 3u) != 3u || !usable_address(next.server)) return 0;
    if (expected_server) {
        if (!equal(next.server, expected_server, 4)) return 0;
        if (type == DHCP_NAK) return DHCP_NAK;
        if (type != DHCP_ACK) return 0;
    } else if (type != DHCP_OFFER) {
        return 0;
    }
    if (!usable_address(next.address) || !(seen & 4u) ||
        !contiguous_mask(next.mask) || !next.seconds)
        return 0;
    copy((uint8_t *)lease, (const uint8_t *)&next, sizeof next);
    return type;
}
