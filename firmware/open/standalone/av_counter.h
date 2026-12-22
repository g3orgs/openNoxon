#ifndef OPENNOXON_STANDALONE_AV_COUNTER_H
#define OPENNOXON_STANDALONE_AV_COUNTER_H

/* Start the 24.576 MHz IEEE1394 time base on the DM840E V1.4 profile. */
void nx_av_counter_start(void);

/* Sample the clocks and print their register state in diagnostic mode. */
void nx_av_counter_report(void);

#endif
