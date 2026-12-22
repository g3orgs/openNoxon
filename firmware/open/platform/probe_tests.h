#ifndef NOXON_PLATFORM_PROBE_TESTS_H
#define NOXON_PLATFORM_PROBE_TESTS_H

#include <stdbool.h>

bool probe_ui_test(void);
bool probe_dhcp_test(void);
bool probe_settings_test(void);
bool probe_http_test(void);
bool probe_pcm_test(void);

#endif
