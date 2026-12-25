/* TCP: not there yet, segments are dropped */

#include <net/net.h>
#include <net/ip.h>

void tcp_input(struct pbuf *p)
{
    pbuf_free(p);
}

void tcp_error(uint32_t dst, uint16_t dport, uint32_t src, uint16_t sport, uint32_t seq, int err)
{
    (void) dst; (void) dport; (void) src; (void) sport; (void) seq; (void) err;
}

void tcp_show(net_print_t out, void *ctx)
{
    (void) out; (void) ctx;
}
