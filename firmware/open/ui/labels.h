#ifndef OPENNOXON_LABELS_H
#define OPENNOXON_LABELS_H

/* Internal LCD vocabulary. Keep identifiers for pending messages so that
 * changing the language while a message is shown also updates the message. */
enum nx_label_id {
#define NX_LABEL(id, de, en, es, fr) NXL_##id,
#include "labels.inc"
#undef NX_LABEL
};

const char *nx_label(enum nx_label_id id);

#endif
