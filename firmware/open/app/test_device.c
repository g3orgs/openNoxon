#include <stdbool.h>
#include <stdio.h>

bool nx_device_selftest(void);

int main(void) {
    if (!nx_device_selftest()) {
        fputs("openNoxon device event loop failed\n", stderr);
        return 1;
    }
    puts("openNoxon device event loop and maintenance callback passed");
    return 0;
}
