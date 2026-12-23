#ifndef OPENNOXON_LWIP_OPTS_H
#define OPENNOXON_LWIP_OPTS_H

#define NO_SYS                         1
#define SYS_LIGHTWEIGHT_PROT           0
#define LWIP_SOCKET                    0
#define LWIP_NETCONN                   0
#define LWIP_IPV4                      1
#define LWIP_IPV6                      0
#define LWIP_ETHERNET                  1
#define LWIP_ARP                       1
#define ETH_PAD_SIZE                   2
#define ETHARP_SUPPORT_VLAN            0
#define ETHARP_TABLE_MATCH_NETIF       1
#define LWIP_TCP                       1
#define MQTT_OUTPUT_RINGBUF_SIZE       1024
#define LWIP_UDP                       1
#define LWIP_ICMP                      1
#define LWIP_DNS                       1
#define LWIP_DHCP                      0
#define LWIP_AUTOIP                    0
#define LWIP_RAW                       0
#define LWIP_IGMP                      0
#define LWIP_NETIF_LOOPBACK            0
#define IP_FORWARD                     0
#define IP_REASSEMBLY                  0
#define IP_FRAG                        0
#define IP_OPTIONS_ALLOWED             0

#define MEM_ALIGNMENT                  8
#define MEM_SIZE                       (24 * 1024)
#define MEMP_NUM_SYS_TIMEOUT           8
#define MEMP_NUM_TCP_PCB               6
#define MEMP_NUM_TCP_PCB_LISTEN        2
#define MEMP_NUM_TCP_SEG               24
#define PBUF_POOL_SIZE                 8
#define PBUF_POOL_BUFSIZE              1536
#define TCP_MSS                        1460
#define TCP_WND                        (4 * TCP_MSS)
/* Batch explicit window updates. Normal and duplicate ACKs remain with lwIP. */
#define TCP_WND_UPDATE_THRESHOLD       (2 * TCP_MSS)
#define TCP_SND_BUF                    (4 * TCP_MSS)
/* One four-segment window can have three full segments behind a gap.
 * Both limits are per connection. The eight-buffer pool stays fixed. */
#define TCP_QUEUE_OOSEQ                1
#define LWIP_TCP_SACK_OUT              1
#define TCP_OOSEQ_MAX_BYTES            (3 * TCP_MSS)
#define TCP_OOSEQ_MAX_PBUFS            3

#endif
