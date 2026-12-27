#include <net/ip.h>
#include <libs/string.h>
#include <butos/errno.h>

struct icmp_hdr {
    uint8_t type, code;
    uint16_t sum;
    uint32_t rest;
} __packed;

/* Bytes of the offending packet's payload quoted in an error */
#define QUOTE   8

static void icmp_send(struct pbuf *p, uint32_t src, uint32_t dst)
{
    struct icmp_hdr *icmp = (struct icmp_hdr *) p->data;
    struct ip_path path;

    icmp->sum = 0;
    icmp->sum = csum_fold(csum_add(0, icmp, p->len));
    if (ip_route(dst, 0, &path))
        pbuf_free(p);
    else
        ip_output(p, &path, src ? src : path.src, dst, IPPROTO_ICMP, IP_DEFAULT_TTL);
}

void icmp_error(struct pbuf *p, int type, int code)
{
    struct ip_hdr *ip = (struct ip_hdr *) p->iphdr;
    size_t hlen = IP_HLEN(ip), n = hlen + MIN(p->len, (size_t) QUOTE);
    struct icmp_hdr *icmp;
    struct pbuf *q;

    /* Never about broadcasts or other errors */
    if (p->broadcast || ip->src == 0 || (ip->proto == IPPROTO_ICMP && p->data[0] != ICMP_ECHO))
        return;
    q = pbuf_alloc(sizeof(*icmp) + n);
    if (q == NULL)
        return;
    icmp = (struct icmp_hdr *) q->data;
    icmp->type = (uint8_t) type;
    icmp->code = (uint8_t) code;
    icmp->rest = 0;
    memcpy(icmp + 1, ip, hlen);
    memcpy((uint8_t *) (icmp + 1) + hlen, p->data, n - hlen);
    icmp_send(q, ip->dst, ip->src);
}

static int unreach_errno(int code)
{
    switch (code) {
    case ICMP_UNREACH_NET:
        return ENETUNREACH;
    case ICMP_UNREACH_PROTO:
        return ENOPROTOOPT;
    case ICMP_UNREACH_PORT:
        return ECONNREFUSED;
    default:
        return EHOSTUNREACH;
    }
}

void icmp_input(struct pbuf *p)
{
    struct ip_hdr *ip = (struct ip_hdr *) p->iphdr, *inner;
    struct icmp_hdr *icmp = (struct icmp_hdr *) p->data;
    struct pbuf *q;

    if (p->len < sizeof(*icmp) || csum_fold(csum_add(0, icmp, p->len)) != 0)
        goto out;
    switch (icmp->type) {
    case ICMP_ECHO:
        if (p->broadcast)
            break;
        q = pbuf_alloc(p->len);
        if (q == NULL)
            break;
        memcpy(q->data, p->data, p->len);
        ((struct icmp_hdr *) q->data)->type = ICMP_ECHOREPLY;
        icmp_send(q, ip->dst, ip->src);
        break;
    case ICMP_UNREACH:
        inner = (struct ip_hdr *) (icmp + 1);
        if (icmp->code == 4 || p->len < sizeof(*icmp) + sizeof(*inner) ||
            p->len < sizeof(*icmp) + IP_HLEN(inner) + QUOTE)
            break;
        ip_unreachable(inner, unreach_errno(icmp->code));
        break;
    default:
        break;                  /* the rest is for raw sockets */
    }
out:
    pbuf_free(p);
}
