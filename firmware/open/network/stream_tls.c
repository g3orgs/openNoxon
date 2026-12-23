#include "stream_tls.h"
#include "stream_tls_roots.inc"

int nx_stream_tls_open(struct nx_stream_tls *tls, const char *hostname, uint32_t utc,
                       const unsigned char seed[NX_TLS_SEED_BYTES])
{
    static const uint16_t suites[] = {
        BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
        BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
    };
    br_ssl_client_init_full(&tls->client, &tls->verifier, TAs, TAs_NUM);
    br_ssl_engine_context *engine = &tls->client.eng;
    br_ssl_engine_set_versions(engine, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_suites(engine, suites, sizeof suites / sizeof suites[0]);
    br_ssl_engine_add_flags(engine, BR_OPT_NO_RENEGOTIATION);
    br_ssl_engine_set_buffers_bidi(engine, tls->input, sizeof tls->input,
                                   tls->output, sizeof tls->output);
    /* BearSSL counts days since 0000-01-01. The NOXON clock supplies UTC. */
    br_x509_minimal_set_time(&tls->verifier, utc / 86400u + 719528u, utc % 86400u);
    br_ssl_engine_inject_entropy(engine, seed, NX_TLS_SEED_BYTES);
    return br_ssl_client_reset(&tls->client, hostname, 0);
}
