#ifndef OPENNOXON_AV_PLL_H
#define OPENNOXON_AV_PLL_H

#include <stdbool.h>

/* DM840E PLL index 1, 44.1 kHz. Save with Port 4 stopped, configure
 * after board calibration, then restore after stopping the port. */
void nx_av_pll_save(void);
enum { NX_AV_PLL_OEM_CSP = 3 };
void nx_av_pll_digital(unsigned mode);
bool nx_av_pll_oem_running(void);
void nx_av_pll_restore(void);

#endif
