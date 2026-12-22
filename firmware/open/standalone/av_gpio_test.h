#ifndef OPENNOXON_STANDALONE_AV_GPIO_TEST_H
#define OPENNOXON_STANDALONE_AV_GPIO_TEST_H

#include <stdbool.h>

/* Call after boot with playback stopped. Keeps GPIO5 muted and restores
 * GPIO4 to reset. GPIO13 is configured high as in AV initialization. */
bool nx_av_gpio_test(void);

/* Apply the 6921 audio matrix settings with playback stopped and DAC reset
 * and mute already asserted. Log the matrix before and after the change. */
bool nx_av_matrix_prepare(void);

#endif
