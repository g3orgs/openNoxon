#ifndef OPENNOXON_AV_TEST_H
#define OPENNOXON_AV_TEST_H

#include <stdbool.h>

/* Stopped player only. T runs the muted tests, Q plays a short quiet tone
 * with a verified profile. Every other playback action cancels the test. */
bool nx_av_test_busy(void);
void nx_av_test_default(void);
void nx_av_test_begin(bool tone);
void nx_av_test_sweep(void);
void nx_av_test_realtime(void);
void nx_av_test_verify(void);
void nx_av_test_qualify(void);
bool nx_av_test_command(int byte);
void nx_av_test_poll(void);
void nx_av_test_stop(void);

#endif
