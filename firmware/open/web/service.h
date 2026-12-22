#ifndef OPENNOXON_WEB_SERVICE_H
#define OPENNOXON_WEB_SERVICE_H

/* lwIP callbacks run on the audio thread. Only feed DMA and sample keys
 * here. Never re-enter the network, decoder or UI while building a reply. */
#ifdef NX_BOARD_WEB
#include "../standalone/board.h"
#endif

static inline void service_hardware(void)
{
#ifdef NX_BOARD_WEB
    nx_board_service();
#endif
}
#endif
