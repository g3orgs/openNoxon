#ifndef OPENNOXON_STREAM_TLS_H
#define OPENNOXON_STREAM_TLS_H

#include "bearssl.h"

enum { NX_TLS_SEED_BYTES = 32 };

struct nx_stream_tls {
    br_ssl_client_context client;
    br_x509_minimal_context verifier;
    unsigned char input[BR_SSL_BUFSIZE_INPUT];
    unsigned char output[BR_SSL_BUFSIZE_OUTPUT];
};

int nx_stream_tls_open(struct nx_stream_tls *tls, const char *hostname, uint32_t utc,
                       const unsigned char seed[NX_TLS_SEED_BYTES]);

#endif
