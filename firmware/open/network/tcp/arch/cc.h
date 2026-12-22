#ifndef OPENNOXON_LWIP_CC_H
#define OPENNOXON_LWIP_CC_H

#include <stdint.h>

uint32_t nx_lwip_random(void);

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define BYTE_ORDER BIG_ENDIAN
#endif

#define LWIP_RAND() nx_lwip_random()
#define LWIP_PLATFORM_DIAG(message) do { } while (0)
#define LWIP_PLATFORM_ASSERT(message) do { (void)(message); __builtin_trap(); } while (0)

#endif
