/*
 * TCP (RFC 9293), with the congestion control of RFC 5681 / 6582 (slow
 * start, congestion avoidance, fast retransmit and NewReno recovery), the
 * retransmission timer of RFC 6298, Nagle's algorithm, delayed ACKs, zero
 * window probes and keepalives. Not implemented: window scaling, SACK,
 * timestamps, urgent data.
 *
 * A connection (struct tcpcb) and its socket have separate lives: a
 * connection waiting to be accepted has no socket yet, one closed by its
 * process goes on without it until both sides are done. tcp_drop ends a
 * connection, and frees it if no socket refers to it.
 *
 * Everything runs with interrupts disabled (see net.h). Sequence numbers
 * are in host byte order, addresses and ports in network order.
 */

#include <net/net.h>
#include <net/inet.h>
#include <net/netif.h>
#include <net/ring.h>
#include <proc/timer.h>
#include <arch/pit.h>
#include <arch/uaccess.h>
#include <mm/kheap.h>
#include <libs/random.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/ioctl.h>
#include <butos/poll.h>
#include <butos/time.h>

#define TH_FIN          0x01
#define TH_SYN          0x02
#define TH_RST          0x04
#define TH_PSH          0x08
#define TH_ACK          0x10

#define OPT_END         0
#define OPT_NOP         1
#define OPT_MSS         2

#define MSS_DEFAULT     536             /* of a peer that doesn't tell */
#define MSS_MIN         64
#define WINDOW_MAX      65535u
#define CWND_MAX        (1024 * 1024)
#define OOO_MAX         128             /* out of order segments kept */

/* Times in ticks */
#define RTO_INIT        (1 * BUTOS_HZ)
#define RTO_MIN         (BUTOS_HZ / 5)
#define RTO_MAX         (60 * BUTOS_HZ)
#define DELACK          (BUTOS_HZ / 25)
#define TIME_WAIT_TIME  (60 * BUTOS_HZ)
#define FIN_WAIT_2_TIME (60 * BUTOS_HZ) /* for a peer that never closes, once our process is gone */
#define SYN_RETRIES     5
#define DATA_RETRIES    12
#define KEEP_IDLE       (7200 * BUTOS_HZ)
#define KEEP_INTVL      (75 * BUTOS_HZ)
#define KEEP_COUNT      9

#define SEQ_LT(a, b)    ((int32_t) ((a) - (b)) < 0)
#define SEQ_LEQ(a, b)   ((int32_t) ((a) - (b)) <= 0)
#define SEQ_GT(a, b)    SEQ_LT(b, a)
#define SEQ_GEQ(a, b)   SEQ_LEQ(b, a)

struct tcp_hdr {
    uint16_t sport, dport;
    uint32_t seq, ack;
    uint8_t off;                /* header length in words << 4 */
    uint8_t flags;
    uint16_t win;
    uint16_t sum;
    uint16_t urp;
} __packed;

/* In an order that lets states be compared: from T_ESTABLISHED on the handshake is done */
enum tcp_state {
    T_CLOSED, T_LISTEN, T_SYN_SENT, T_SYN_RCVD, T_ESTABLISHED, T_CLOSE_WAIT, T_FIN_WAIT_1, T_FIN_WAIT_2,
    T_CLOSING, T_LAST_ACK, T_TIME_WAIT,
};

static const char *const state_names[] = {
    "CLOSED", "LISTEN", "SYN_SENT", "SYN_RCVD", "ESTABLISHED", "CLOSE_WAIT", "FIN_WAIT_1", "FIN_WAIT_2",
    "CLOSING", "LAST_ACK", "TIME_WAIT",
};

struct tcpcb {
    struct tcpcb *next;         /* every one, see pcbs */
    enum tcp_state state;
    struct socket *so;          /* NULL: not accepted yet, or closed by its process */
    int reuse;                  /* SO_REUSEADDR, for when so is gone */
    uint32_t laddr, faddr;
    uint16_t lport, fport;

    /* Listening: connections not accepted yet, oldest first, some still in T_SYN_RCVD */
    struct tcpcb *pending;
    int npending, backlog;
    struct tcpcb *listener, *pending_next;

    /* Sending. snd holds the bytes from snd_una on, sent or not */
    uint32_t iss, snd_una, snd_nxt, snd_max;
    uint32_t snd_wnd, max_wnd;
    uint32_t snd_wl1, snd_wl2;  /* segment of the last window update */
    struct ring snd;
    int fin_queued;             /* a FIN follows the data */
    uint16_t mss;
    int nodelay;

    /* Congestion control */
    uint32_t cwnd, ssthresh;
    int dupacks;
    int recovering;             /* until recover is acknowledged */
    uint32_t recover;

    /* Receiving */
    uint32_t irs, rcv_nxt;
    uint32_t rcv_adv;           /* end of the window the peer knows about */
    struct ring rcv;
    struct pbuf *ooo;           /* sorted by seq, may overlap */
    int nooo;
    int fin_rcvd;
    int unacked;                /* segments received since the last ACK sent */
    int shut_rd;

    /* Timers */
    struct timer rexmt;         /* retransmission, or window probe */
    struct timer delack;
    struct timer life;          /* TIME_WAIT, FIN_WAIT_2, keepalive */
    int srtt, rttvar;           /* ticks * 8, ticks * 4 */
    uint32_t rto;
    int backoff, retries;
    int timing;                 /* measuring the round trip of the segment ending at rtt_seq */
    uint32_t rtt_seq, rtt_start;
    uint32_t last_rx;
    uint32_t keepidle, keepintvl;
    int keepcnt, probes;

    int connecting;             /* connect() didn't report the outcome yet */
};

/* A received segment */
struct seg {
    uint32_t seq, ack, win;
    int flags;
    size_t len;                 /* of the data */
    uint16_t mss;               /* 0: no option */
};

static struct tcpcb *pcbs;

static void tcp_output(struct tcpcb *tp, int force);

/* ---- life cycle ---- */

static struct tcpcb *tcp_new(void)
{
    struct tcpcb *tp = kcalloc(1, sizeof(*tp));

    if (tp == NULL)
        return NULL;
    tp->keepidle = KEEP_IDLE;
    tp->keepintvl = KEEP_INTVL;
    tp->keepcnt = KEEP_COUNT;
    tp->mss = MSS_DEFAULT;
    tp->rto = RTO_INIT;
    tp->next = pcbs;
    pcbs = tp;

    return tp;
}

static void stop_timers(struct tcpcb *tp)
{
    timer_cancel(&tp->rexmt);
    timer_cancel(&tp->delack);
    timer_cancel(&tp->life);
}

static void free_ooo(struct tcpcb *tp)
{
    pbuf_free_list(tp->ooo);
    tp->ooo = NULL;
    tp->nooo = 0;
}

/* Takes a connection out of the queue of its listener */
static void leave_listener(struct tcpcb *tp)
{
    struct tcpcb **link;

    if (tp->listener == NULL)
        return;
    for (link = &tp->listener->pending; *link != tp; link = &(*link)->pending_next)
        ;
    *link = tp->pending_next;
    tp->listener->npending--;
    tp->listener = tp->pending_next = NULL;
}

static void tcp_free(struct tcpcb *tp)
{
    struct tcpcb **link;

    stop_timers(tp);
    leave_listener(tp);
    free_ooo(tp);
    ring_free(&tp->snd);
    ring_free(&tp->rcv);
    for (link = &pcbs; *link != tp; link = &(*link)->next)
        ;
    *link = tp->next;
    kfree(tp);
}

/* The connection is over (err: positive errno for the process, 0 if all went well).
   tp may not exist anymore afterwards */
static void tcp_drop(struct tcpcb *tp, int err)
{
    struct socket *so = tp->so;

    if (so == NULL) {
        tcp_free(tp);
        return;
    }
    stop_timers(tp);
    free_ooo(tp);
    ring_free(&tp->snd);
    tp->state = T_CLOSED;
    /* What was received can still be read */
    if (err)
        so->err = err;
    sock_wake(so);
}

/* ---- transmission of segments ---- */

/* Sends a segment without a connection behind it (RST) */
static void send_raw(uint32_t src, uint32_t dst, uint16_t sport, uint16_t dport, uint32_t seq, uint32_t ack,
                     int flags)
{
    struct ip_path path;
    struct tcp_hdr *th;
    struct pbuf *p;

    if (ip_route(dst, 0, &path))
        return;
    p = pbuf_alloc(sizeof(*th));
    if (p == NULL)
        return;
    th = (struct tcp_hdr *) p->data;
    memset(th, 0, sizeof(*th));
    th->sport = sport;
    th->dport = dport;
    th->seq = htonl(seq);
    th->ack = htonl(ack);
    th->off = sizeof(*th) / 4 << 4;
    th->flags = (uint8_t) flags;
    th->sum = csum_transport(src, dst, IPPROTO_TCP, th, sizeof(*th));
    ip_output(p, &path, src, dst, IPPROTO_TCP, IP_DEFAULT_TTL);
}

/* Refuses a segment that belongs to no connection */
static void refuse(const struct ip_hdr *ip, const struct tcp_hdr *th, const struct seg *s)
{
    if (s->flags & TH_RST)
        return;
    if (s->flags & TH_ACK)
        send_raw(ip->dst, ip->src, th->dport, th->sport, s->ack, 0, TH_RST);
    else
        send_raw(ip->dst, ip->src, th->dport, th->sport, 0,
                 s->seq + (uint32_t) s->len + !!(s->flags & TH_SYN) + !!(s->flags & TH_FIN), TH_RST | TH_ACK);
}

/* Tells the peer that the connection is gone, and drops it */
static void tcp_abort(struct tcpcb *tp, int err)
{
    if (tp->state >= T_SYN_RCVD && tp->state != T_TIME_WAIT)
        send_raw(tp->laddr, tp->faddr, tp->lport, tp->fport, tp->snd_max, tp->rcv_nxt, TH_RST | TH_ACK);
    tcp_drop(tp, err);
}

/* Window to advertise: never takes back what was already offered, and doesn't grow by crumbs */
static uint32_t rcv_window(struct tcpcb *tp)
{
    uint32_t space = tp->rcv.buf != NULL ? (uint32_t) ring_space(&tp->rcv) : WINDOW_MAX;
    uint32_t offered = SEQ_GT(tp->rcv_adv, tp->rcv_nxt) ? tp->rcv_adv - tp->rcv_nxt : 0;

    space = MIN(space, WINDOW_MAX);
    if (space < MIN((uint32_t) tp->mss, RING_SIZE / 4) || space < offered)
        return offered;

    return space;
}

static int bound_if(struct tcpcb *tp)
{
    return tp->so != NULL ? tp->so->bound_if : 0;
}

/* Sends len bytes of the queue from sequence number seq, with the current ACK and window */
static void send_segment(struct tcpcb *tp, uint32_t seq, size_t len, int flags)
{
    size_t hlen = sizeof(struct tcp_hdr) + ((flags & TH_SYN) ? 4 : 0);
    struct ip_path path;
    struct tcp_hdr *th;
    struct pbuf *p;
    uint32_t win;

    if (ip_route(tp->faddr, bound_if(tp), &path))
        return;                 /* like a lost packet: the timers will try again */
    p = pbuf_alloc(hlen + len);
    if (p == NULL)
        return;
    win = rcv_window(tp);
    th = (struct tcp_hdr *) p->data;
    th->sport = tp->lport;
    th->dport = tp->fport;
    th->seq = htonl(seq);
    th->ack = (flags & TH_ACK) ? htonl(tp->rcv_nxt) : 0;
    th->off = (uint8_t) (hlen / 4 << 4);
    th->flags = (uint8_t) flags;
    th->win = htons(win);
    th->sum = 0;
    th->urp = 0;
    if (flags & TH_SYN) {
        uint8_t *opt = (uint8_t *) (th + 1);
        int mss = path.ifp->mtu - (int) sizeof(struct ip_hdr) - (int) sizeof(*th);

        opt[0] = OPT_MSS;
        opt[1] = 4;
        opt[2] = (uint8_t) (mss >> 8);
        opt[3] = (uint8_t) mss;
    }
    if (len > 0)
        ring_peek(&tp->snd, seq - tp->snd_una, p->data + hlen, len);
    th->sum = csum_transport(tp->laddr, tp->faddr, IPPROTO_TCP, th, p->len);
    if (flags & TH_ACK) {
        tp->rcv_adv = tp->rcv_nxt + win;
        tp->unacked = 0;
        timer_cancel(&tp->delack);
    }
    ip_output(p, &path, tp->laddr, tp->faddr, IPPROTO_TCP, tp->so != NULL ? tp->so->ttl : IP_DEFAULT_TTL);
}

static void send_ack(struct tcpcb *tp)
{
    send_segment(tp, tp->snd_max, 0, TH_ACK);
}

/* ---- timers ---- */

static void rexmt_timeout(void *arg);

static void start_rexmt(struct tcpcb *tp)
{
    timer_set(&tp->rexmt, MIN(tp->rto << MIN(tp->backoff, 12), (uint32_t) RTO_MAX), rexmt_timeout, tp);
}

/* SYN, or SYN and ACK, according to the state */
static void send_syn(struct tcpcb *tp)
{
    send_segment(tp, tp->iss, 0, tp->state == T_SYN_SENT ? TH_SYN : TH_SYN | TH_ACK);
    start_rexmt(tp);
}

static void rexmt_timeout(void *arg)
{
    struct tcpcb *tp = arg;
    size_t n;

    if (++tp->retries > (tp->state < T_ESTABLISHED ? SYN_RETRIES : DATA_RETRIES)) {
        tcp_abort(tp, ETIMEDOUT);
        goto out;
    }
    tp->backoff++;
    tp->timing = 0;             /* an ACK wouldn't tell which copy it is for */
    if (tp->state < T_ESTABLISHED) {
        send_syn(tp);
    } else if (tp->snd.len > 0 && (tp->snd_wnd == 0 || tp->snd_nxt == tp->snd_una)) {
        /* The window is closed (or too small to be worth using) and the update that opens
           it may be lost: one more byte forces an answer. The peer may refuse the byte */
        n = MIN(MAX(tp->snd_wnd, 1u), MIN((uint32_t) tp->mss, (uint32_t) tp->snd.len));
        send_segment(tp, tp->snd_una, n, TH_ACK | TH_PSH);
        if (SEQ_LT(tp->snd_max, tp->snd_una + n))
            tp->snd_max = tp->snd_una + (uint32_t) n;
        tp->snd_nxt = tp->snd_una;
        start_rexmt(tp);
    } else {
        tp->ssthresh = MAX(MIN(tp->snd_wnd, tp->cwnd) / 2, 2u * tp->mss);
        tp->cwnd = tp->mss;
        tp->recovering = 0;
        tp->dupacks = 0;
        tp->snd_nxt = tp->snd_una;
        tcp_output(tp, 0);
    }
out:
    net_poll();
}

static void delack_timeout(void *arg)
{
    send_ack(arg);
    net_poll();
}

static void life_timeout(void *arg)
{
    struct tcpcb *tp = arg;
    uint32_t idle = ticks - tp->last_rx;

    if (tp->state == T_TIME_WAIT || (tp->state == T_FIN_WAIT_2 && tp->so == NULL)) {
        tcp_drop(tp, 0);
    } else if (tp->so != NULL && (tp->so->options & SOPT_KEEPALIVE)) {
        if (idle < tp->keepidle) {
            tp->probes = 0;
            timer_set(&tp->life, tp->keepidle - idle, life_timeout, tp);
        } else if (tp->probes >= tp->keepcnt) {
            tcp_abort(tp, ETIMEDOUT);
        } else {
            /* Something already acknowledged: a live peer answers with an ACK */
            tp->probes++;
            send_segment(tp, tp->snd_una - 1, 0, TH_ACK);
            timer_set(&tp->life, tp->keepintvl, life_timeout, tp);
        }
    }
    net_poll();
}

static void start_keepalive(struct tcpcb *tp)
{
    if (tp->state >= T_ESTABLISHED && tp->state != T_TIME_WAIT && tp->so != NULL &&
        (tp->so->options & SOPT_KEEPALIVE)) {
        tp->probes = 0;
        timer_set(&tp->life, tp->keepidle, life_timeout, tp);
    }
}

static void enter_time_wait(struct tcpcb *tp)
{
    stop_timers(tp);
    free_ooo(tp);
    ring_free(&tp->snd);
    tp->state = T_TIME_WAIT;
    timer_set(&tp->life, TIME_WAIT_TIME, life_timeout, tp);
    if (tp->so != NULL)
        sock_wake(tp->so);
}

/* ---- output ---- */

/* Sends whatever the windows allow; with force at least an ACK */
static void tcp_output(struct tcpcb *tp, int force)
{
    if (tp->state < T_ESTABLISHED)
        return;
    while (tp->state != T_TIME_WAIT) {
        uint32_t off = tp->snd_nxt - tp->snd_una, queued = (uint32_t) tp->snd.len;
        uint32_t win = MIN(tp->snd_wnd, tp->cwnd), len = 0;
        int fin = 0, flags = TH_ACK;

        if (off <= queued) {
            len = MIN(queued - off, win > off ? win - off : 0);
            len = MIN(len, (uint32_t) tp->mss);
            fin = tp->fin_queued && off + len == queued;
        }
        /* Small segments: only the last one, with nothing else in flight (Nagle), or a good
           part of the largest window this peer has ever had */
        if (len > 0 && len < tp->mss && !fin && !SEQ_LT(tp->snd_nxt, tp->snd_max) &&
            !(off + len == queued && (off == 0 || tp->nodelay)) && len < tp->max_wnd / 2)
            len = 0;
        if (len == 0 && !fin)
            break;
        if (off + len == queued)
            flags |= TH_PSH;
        if (fin)
            flags |= TH_FIN;
        if (!tp->timing && tp->snd_nxt == tp->snd_max) {
            tp->timing = 1;
            tp->rtt_seq = tp->snd_nxt + len + (uint32_t) fin;
            tp->rtt_start = ticks;
        }
        send_segment(tp, tp->snd_nxt, len, flags);
        force = 0;
        tp->snd_nxt += len + (uint32_t) fin;
        if (SEQ_GT(tp->snd_nxt, tp->snd_max))
            tp->snd_max = tp->snd_nxt;
        if (!tp->rexmt.active)
            start_rexmt(tp);
    }
    if (force)
        send_ack(tp);
    /* Data that can't go and nothing in flight whose ACK would bring news: probe the window */
    if (tp->snd.len > 0 && tp->snd_nxt == tp->snd_una && !tp->rexmt.active)
        start_rexmt(tp);
}

/* ---- input ---- */

static struct tcpcb *find_conn(uint32_t laddr, uint16_t lport, uint32_t faddr, uint16_t fport)
{
    for (struct tcpcb *tp = pcbs; tp != NULL; tp = tp->next)
        if (tp->state > T_LISTEN && tp->lport == lport && tp->fport == fport && tp->faddr == faddr &&
            tp->laddr == laddr)
            return tp;

    return NULL;
}

static struct tcpcb *find_listener(uint32_t laddr, uint16_t lport, int ifindex)
{
    struct tcpcb *best = NULL;

    for (struct tcpcb *tp = pcbs; tp != NULL; tp = tp->next) {
        if (tp->state != T_LISTEN || tp->lport != lport || (tp->laddr != 0 && tp->laddr != laddr) ||
            (bound_if(tp) != 0 && bound_if(tp) != ifindex))
            continue;
        if (best == NULL || tp->laddr != 0)
            best = tp;
    }

    return best;
}

static uint16_t parse_mss(const uint8_t *opt, size_t n)
{
    while (n > 0 && *opt != OPT_END) {
        if (*opt == OPT_NOP) {
            opt++;
            n--;
            continue;
        }
        if (n < 2 || opt[1] < 2 || opt[1] > n)
            break;
        if (*opt == OPT_MSS && opt[1] == 4)
            return (uint16_t) (opt[2] << 8 | opt[3]);
        n -= opt[1];
        opt += opt[1];
    }

    return 0;
}

/* Segment size for a connection, from the option of the peer and the interface */
static void set_mss(struct tcpcb *tp, uint16_t peer)
{
    struct ip_path path;
    int mss = peer ? peer : MSS_DEFAULT;

    if (ip_route(tp->faddr, bound_if(tp), &path) == 0)
        mss = MIN(mss, path.ifp->mtu - (int) (sizeof(struct ip_hdr) + sizeof(struct tcp_hdr)));
    tp->mss = (uint16_t) MAX(mss, MSS_MIN);
    tp->cwnd = 10u * tp->mss;
    tp->ssthresh = CWND_MAX;
}

static void set_window(struct tcpcb *tp, const struct seg *s)
{
    tp->snd_wnd = s->win;
    tp->max_wnd = MAX(tp->max_wnd, s->win);
    tp->snd_wl1 = s->seq;
    tp->snd_wl2 = s->ack;
}

static void init_send(struct tcpcb *tp)
{
    tp->iss = random_next();
    tp->snd_una = tp->iss;
    tp->snd_nxt = tp->snd_max = tp->iss + 1;
    tp->fin_queued = 0;
    tp->retries = tp->backoff = 0;
    tp->timing = 1;
    tp->rtt_seq = tp->snd_max;
    tp->rtt_start = ticks;
}

static void update_rtt(struct tcpcb *tp)
{
    int m = (int) (ticks - tp->rtt_start), delta;

    if (tp->srtt != 0) {
        delta = m - (tp->srtt >> 3);
        tp->srtt = MAX(tp->srtt + delta, 1);
        tp->rttvar = MAX(tp->rttvar + ABS(delta) - (tp->rttvar >> 2), 1);
    } else {
        tp->srtt = MAX(m << 3, 1);
        tp->rttvar = MAX(m << 1, 1);
    }
    tp->rto = (uint32_t) MIN(MAX((tp->srtt >> 3) + tp->rttvar, RTO_MIN), RTO_MAX);
    tp->timing = 0;
}

/* A SYN for a listening socket */
static void listen_input(struct tcpcb *l, const struct ip_hdr *ip, const struct tcp_hdr *th, const struct seg *s)
{
    struct tcpcb *tp, **tail;

    if (s->flags & TH_RST)
        return;
    if (s->flags & TH_ACK) {
        refuse(ip, th, s);
        return;
    }
    /* A full queue ignores the SYN: the peer will send it again */
    if (!(s->flags & TH_SYN) || l->npending >= l->backlog)
        return;
    tp = tcp_new();
    if (tp == NULL)
        return;
    tp->state = T_SYN_RCVD;
    tp->reuse = l->so != NULL && (l->so->options & SOPT_REUSEADDR);
    tp->nodelay = l->nodelay;
    tp->keepidle = l->keepidle;
    tp->keepintvl = l->keepintvl;
    tp->keepcnt = l->keepcnt;
    tp->laddr = ip->dst;
    tp->lport = th->dport;
    tp->faddr = ip->src;
    tp->fport = th->sport;
    tp->irs = s->seq;
    tp->rcv_nxt = tp->rcv_adv = s->seq + 1;
    tp->last_rx = ticks;
    set_mss(tp, s->mss);
    init_send(tp);
    set_window(tp, s);
    tp->listener = l;
    for (tail = &l->pending; *tail != NULL; tail = &(*tail)->pending_next)
        ;
    *tail = tp;
    l->npending++;
    send_syn(tp);
}

/* The handshake is over: 0, or -1 if the connection had to be dropped */
static int established(struct tcpcb *tp, const struct seg *s)
{
    if ((tp->snd.buf == NULL && ring_alloc(&tp->snd)) || (tp->rcv.buf == NULL && ring_alloc(&tp->rcv))) {
        tcp_abort(tp, ENOBUFS);
        return -1;
    }
    timer_cancel(&tp->rexmt);
    if (tp->timing && tp->retries == 0)
        update_rtt(tp);
    tp->timing = 0;
    tp->retries = tp->backoff = 0;
    tp->snd_una = s->ack;
    set_window(tp, s);
    tp->state = T_ESTABLISHED;
    start_keepalive(tp);
    if (tp->so != NULL)
        sock_wake(tp->so);
    else if (tp->listener != NULL && tp->listener->so != NULL)
        sock_wake(tp->listener->so);

    return 0;
}

static void syn_sent_input(struct tcpcb *tp, const struct ip_hdr *ip, const struct tcp_hdr *th,
                           const struct seg *s)
{
    int ack_ok = (s->flags & TH_ACK) && s->ack == tp->snd_max;

    if ((s->flags & TH_ACK) && !ack_ok) {
        refuse(ip, th, s);
        return;
    }
    if (s->flags & TH_RST) {
        if (ack_ok)
            tcp_drop(tp, ECONNREFUSED);
        return;
    }
    if (!(s->flags & TH_SYN))
        return;
    tp->irs = s->seq;
    tp->rcv_nxt = tp->rcv_adv = s->seq + 1;
    set_mss(tp, s->mss);
    if (ack_ok) {
        if (established(tp, s) == 0)
            send_ack(tp);
        return;
    }
    /* Both ends connected to each other at the same time */
    set_window(tp, s);
    tp->state = T_SYN_RCVD;
    tp->retries = tp->backoff = 0;
    send_syn(tp);
}

/* Handles the acknowledgment of s. Returns -1 if the connection is gone */
static int process_ack(struct tcpcb *tp, const struct seg *s)
{
    uint32_t acked, flight = tp->snd_max - tp->snd_una;
    size_t data;

    if (SEQ_LEQ(s->ack, tp->snd_una)) {
        int dup = s->ack == tp->snd_una && s->len == 0 && !(s->flags & TH_FIN) && s->win == tp->snd_wnd &&
                  flight > 0 && s->win > 0;

        if (s->ack == tp->snd_una && tp->snd_wnd == 0)
            tp->retries = 0;    /* the peer answers the probes: it's alive */
        if (!dup)
            return 0;
        tp->dupacks++;
        if (tp->dupacks == 3 && !tp->recovering) {
            /* A segment is missing: send it again without waiting for the timer */
            tp->ssthresh = MAX(flight / 2, 2u * tp->mss);
            tp->recover = tp->snd_max;
            tp->recovering = 1;
            tp->timing = 0;
            tp->cwnd = tp->ssthresh + 3u * tp->mss;
            goto retransmit;
        }
        if (tp->dupacks > 3 && tp->recovering)
            tp->cwnd = MIN(tp->cwnd + tp->mss, (uint32_t) CWND_MAX);
        return 0;
    }

    acked = s->ack - tp->snd_una;
    if (tp->timing && SEQ_GEQ(s->ack, tp->rtt_seq))
        update_rtt(tp);
    tp->retries = tp->backoff = 0;
    tp->dupacks = 0;
    data = MIN((size_t) acked, tp->snd.len);
    ring_drop(&tp->snd, data);
    tp->snd_una = s->ack;
    if (SEQ_LT(tp->snd_nxt, tp->snd_una))
        tp->snd_nxt = tp->snd_una;
    timer_cancel(&tp->rexmt);
    if (tp->snd_una != tp->snd_max)
        start_rexmt(tp);
    if (tp->so != NULL && data > 0)
        sock_wake(tp->so);

    if (acked > data) {
        /* Our FIN too */
        switch (tp->state) {
        case T_FIN_WAIT_1:
            tp->state = T_FIN_WAIT_2;
            if (tp->so == NULL)
                timer_set(&tp->life, FIN_WAIT_2_TIME, life_timeout, tp);
            break;
        case T_CLOSING:
            enter_time_wait(tp);
            return 0;
        case T_LAST_ACK:
            tcp_drop(tp, 0);
            return -1;
        default:
            break;
        }
    }

    if (tp->recovering) {
        if (SEQ_GEQ(s->ack, tp->recover)) {
            tp->recovering = 0;
            tp->cwnd = tp->ssthresh;
        } else {
            /* Partial: the next hole starts right here */
            tp->cwnd = MAX(tp->cwnd > acked ? tp->cwnd - acked : 0, (uint32_t) tp->mss) + tp->mss;
            goto retransmit;
        }
    } else if (tp->cwnd < tp->ssthresh) {
        tp->cwnd = MIN(tp->cwnd + MIN(acked, (uint32_t) tp->mss), (uint32_t) CWND_MAX);
    } else {
        tp->cwnd = MIN(tp->cwnd + MAX((uint32_t) tp->mss * tp->mss / tp->cwnd, 1u), (uint32_t) CWND_MAX);
    }

    return 0;

retransmit:
    data = MIN((size_t) tp->mss, tp->snd.len);
    send_segment(tp, tp->snd_una, data,
                 TH_ACK | (tp->fin_queued && data == tp->snd.len && SEQ_GT(tp->snd_max, tp->snd_una + data) ?
                           TH_FIN : 0));
    start_rexmt(tp);

    return 0;
}

/* Appends data at rcv_nxt; the window guarantees that there is room */
static void accept_data(struct tcpcb *tp, const uint8_t *data, size_t len, int fin)
{
    size_t put = ring_put(&tp->rcv, data, len);

    tp->rcv_nxt += (uint32_t) put;
    if (fin && put == len && !tp->fin_rcvd) {
        tp->fin_rcvd = 1;
        tp->rcv_nxt++;
    }
}

/* Keeps a segment that came too early (owns p, whose data is that of the segment) */
static void queue_ooo(struct tcpcb *tp, struct pbuf *p, uint32_t seq, int fin)
{
    struct pbuf **link = &tp->ooo;

    p->seq = seq;
    p->fin = fin;
    while (*link != NULL && SEQ_LT((*link)->seq, seq))
        link = &(*link)->next;
    if (tp->nooo >= OOO_MAX || (*link != NULL && (*link)->seq == seq && (*link)->len >= p->len)) {
        pbuf_free(p);
        return;
    }
    p->next = *link;
    *link = p;
    tp->nooo++;
}

/* Takes the segments that aren't early anymore, returns how many */
static int drain_ooo(struct tcpcb *tp)
{
    int n = 0;

    while (tp->ooo != NULL && SEQ_LEQ(tp->ooo->seq, tp->rcv_nxt)) {
        struct pbuf *p = tp->ooo;
        size_t old = tp->rcv_nxt - p->seq;

        tp->ooo = p->next;
        tp->nooo--;
        n++;
        if (old < p->len || (old == p->len && p->fin))
            accept_data(tp, p->data + old, p->len - old, p->fin);
        pbuf_free(p);
    }

    return n;
}

/* Data and FIN of a segment already cut to the window (owns p). Returns whether to ACK at once */
static int process_data(struct tcpcb *tp, struct pbuf *p, const struct seg *s)
{
    int fin = (s->flags & TH_FIN) != 0, ack_now = 0;

    if ((s->len == 0 && !fin) || tp->fin_rcvd) {
        pbuf_free(p);
        return 0;
    }
    if (s->seq != tp->rcv_nxt) {
        queue_ooo(tp, p, s->seq, fin);
        return 1;               /* a duplicate ACK tells what is missing */
    }
    accept_data(tp, p->data, s->len, fin);
    pbuf_free(p);
    if (drain_ooo(tp) || ++tp->unacked >= 2)
        ack_now = 1;
    if (tp->fin_rcvd) {
        ack_now = 1;
        switch (tp->state) {
        case T_ESTABLISHED:
            tp->state = T_CLOSE_WAIT;
            break;
        case T_FIN_WAIT_1:
            tp->state = T_CLOSING;
            break;
        case T_FIN_WAIT_2:
            send_ack(tp);
            enter_time_wait(tp);
            return 0;
        default:
            break;
        }
    }
    if (!ack_now)
        timer_set(&tp->delack, DELACK, delack_timeout, tp);
    if (tp->so != NULL)
        sock_wake(tp->so);

    return ack_now;
}

/* Segment for a connection from T_SYN_RCVD on (owns p, whose data is that of the segment) */
static void conn_input(struct tcpcb *tp, struct pbuf *p, struct seg *s)
{
    uint32_t wnd = SEQ_GT(tp->rcv_adv, tp->rcv_nxt) ? tp->rcv_adv - tp->rcv_nxt : 0, ahead;
    int ack_now = 0;

    if (s->flags & TH_RST) {
        if (tp->state == T_TIME_WAIT)
            goto drop;          /* it must last (RFC 1337) */
        if (s->seq == tp->rcv_nxt)
            tcp_drop(tp, tp->state == T_SYN_RCVD && tp->so != NULL ? ECONNREFUSED :
                         tp->state == T_CLOSE_WAIT ? EPIPE : ECONNRESET);
        else if (SEQ_GT(s->seq, tp->rcv_nxt) && SEQ_LT(s->seq, tp->rcv_nxt + wnd))
            send_ack(tp);       /* maybe forged: a real peer will reset again (RFC 5961) */
        goto drop;
    }
    if (tp->state == T_SYN_RCVD && (s->flags & TH_SYN) && s->seq == tp->irs) {
        if (!(s->flags & TH_ACK)) {
            send_syn(tp);       /* our answer got lost */
            goto drop;
        }
        s->flags &= ~TH_SYN;    /* simultaneous open: the rest is an ACK */
        s->seq++;
    }

    /* Cut what was already received, */
    if (SEQ_LT(s->seq, tp->rcv_nxt)) {
        uint32_t old = tp->rcv_nxt - s->seq;

        if (s->flags & TH_SYN) {
            s->flags &= ~TH_SYN;
            s->seq++;
            old--;
        }
        ack_now = 1;
        if (old > s->len || (old == s->len && !(s->flags & TH_FIN))) {
            old = (uint32_t) s->len;
            s->flags &= ~TH_FIN;
        }
        pbuf_pull(p, old);
        s->len -= old;
        s->seq = tp->rcv_nxt;
    }
    /* and what is beyond the window */
    ahead = s->seq - tp->rcv_nxt;
    if (ahead + s->len + !!(s->flags & TH_FIN) > wnd && (s->len > 0 || ahead > wnd)) {
        ack_now = 1;
        if (ahead > 0 && ahead >= wnd) {
            send_ack(tp);
            goto drop;
        }
        if (ahead + s->len > wnd) {
            s->len = wnd - ahead;
            p->len = s->len;
            s->flags &= ~TH_FIN;
        }
    }
    if (s->flags & TH_SYN) {
        send_ack(tp);
        goto drop;
    }
    if (!(s->flags & TH_ACK))
        goto drop;

    if (tp->state == T_SYN_RCVD) {
        if (s->ack != tp->snd_max) {
            send_raw(tp->laddr, tp->faddr, tp->lport, tp->fport, s->ack, 0, TH_RST);
            goto drop;
        }
        if (established(tp, s))
            goto drop;
        if (tp->fin_queued)
            tp->state = T_FIN_WAIT_1;
    }
    if (tp->state == T_TIME_WAIT) {
        /* Our last ACK got lost */
        if (ack_now)
            send_ack(tp);
        timer_set(&tp->life, TIME_WAIT_TIME, life_timeout, tp);
        goto drop;
    }
    if (SEQ_GT(s->ack, tp->snd_max)) {
        send_ack(tp);           /* of something never sent */
        goto drop;
    }
    if (process_ack(tp, s))
        goto drop;
    if (SEQ_GEQ(s->ack, tp->snd_una) &&
        (SEQ_LT(tp->snd_wl1, s->seq) || (tp->snd_wl1 == s->seq && SEQ_LEQ(tp->snd_wl2, s->ack)))) {
        if (tp->snd_wnd == 0 && s->win > 0) {
            /* No more probes: start again from the first byte the peer doesn't have */
            timer_cancel(&tp->rexmt);
            tp->backoff = tp->retries = 0;
            tp->snd_nxt = tp->snd_una;
        }
        set_window(tp, s);
    }
    if (tp->state == T_TIME_WAIT)
        goto drop;
    /* Nobody will ever read this */
    if (s->len > 0 && tp->so == NULL && tp->listener == NULL) {
        tcp_abort(tp, 0);
        goto drop;
    }
    if (process_data(tp, p, s))
        ack_now = 1;
    tcp_output(tp, ack_now && tp->state != T_TIME_WAIT);
    return;
drop:
    pbuf_free(p);
}

void tcp_input(struct pbuf *p)
{
    struct ip_hdr *ip = (struct ip_hdr *) p->iphdr;
    struct tcp_hdr *th = (struct tcp_hdr *) p->data;
    struct tcpcb *tp;
    struct seg s;
    size_t hlen;

    if (p->broadcast || p->len < sizeof(*th))
        goto drop;
    hlen = (size_t) (th->off >> 4) * 4;
    if (hlen < sizeof(*th) || hlen > p->len || csum_transport(ip->src, ip->dst, IPPROTO_TCP, th, p->len) != 0)
        goto drop;
    s.seq = ntohl(th->seq);
    s.ack = ntohl(th->ack);
    s.win = ntohs(th->win);
    s.flags = th->flags;
    s.len = p->len - hlen;
    s.mss = (s.flags & TH_SYN) ? parse_mss((uint8_t *) (th + 1), hlen - sizeof(*th)) : 0;

    tp = find_conn(ip->dst, th->dport, ip->src, th->sport);
    if (tp != NULL && tp->state == T_TIME_WAIT && (s.flags & (TH_SYN | TH_ACK | TH_RST)) == TH_SYN &&
        SEQ_GT(s.seq, tp->rcv_nxt)) {
        /* The same ports used again for a new connection */
        tcp_drop(tp, 0);
        tp = NULL;
    }
    if (tp == NULL) {
        tp = find_listener(ip->dst, th->dport, p->ifp->index);
        if (tp != NULL)
            listen_input(tp, ip, th, &s);
        else
            refuse(ip, th, &s);
        goto drop;
    }
    tp->last_rx = ticks;
    tp->probes = 0;
    if (tp->state == T_SYN_SENT) {
        syn_sent_input(tp, ip, th, &s);
        goto drop;
    }
    pbuf_pull(p, hlen);
    conn_input(tp, p, &s);
    return;
drop:
    pbuf_free(p);
}

void tcp_error(uint32_t dst, uint16_t dport, uint32_t src, uint16_t sport, uint32_t seq, int err)
{
    struct tcpcb *tp = find_conn(src, sport, dst, dport);

    /* Fatal only for a connection being made: afterwards it may be a passing problem */
    if (tp != NULL && tp->state == T_SYN_SENT && seq == tp->iss)
        tcp_drop(tp, err);
}

/* ---- sockets ---- */

static int tcp_create(struct socket *so)
{
    uint32_t flags = net_lock();
    struct tcpcb *tp = tcp_new();

    if (tp != NULL) {
        tp->so = so;
        so->pcb = tp;
        so->ttl = IP_DEFAULT_TTL;
    }
    net_unlock(flags);

    return tp != NULL ? 0 : -ENOMEM;
}

static int reusable(const struct tcpcb *tp)
{
    return tp->so != NULL ? (tp->so->options & SOPT_REUSEADDR) != 0 : tp->reuse;
}

static int port_used(uint16_t port, uint32_t laddr)
{
    for (struct tcpcb *tp = pcbs; tp != NULL; tp = tp->next)
        if (tp->lport == port && (laddr == 0 || tp->laddr == 0 || tp->laddr == laddr))
            return 1;

    return 0;
}

static int tcp_bind(struct socket *so, const struct sockaddr *addr, size_t len)
{
    const struct sockaddr_in *sin = (const struct sockaddr_in *) addr;
    struct tcpcb *tp = so->pcb;
    uint32_t laddr = sin->sin_addr.s_addr, flags;
    uint16_t port = sin->sin_port;
    int err = in_addr_check(addr, len);

    if (err)
        return err;
    if (!inet_may_bind(port))
        return -EACCES;
    flags = net_lock();
    if (tp->lport != 0 || tp->state != T_CLOSED) {
        err = -EINVAL;
    } else if (laddr != 0 && netif_by_addr(laddr) == NULL) {
        err = -EADDRNOTAVAIL;
    } else if (port == 0) {
        port = inet_pick_port(port_used, laddr);
        if (port == 0)
            err = -EADDRINUSE;
    } else {
        /* With SO_REUSEADDR on both sides, only a listening socket keeps its port for itself */
        for (struct tcpcb *o = pcbs; o != NULL; o = o->next)
            if (o->lport == port && (laddr == 0 || o->laddr == 0 || o->laddr == laddr) &&
                (o->state == T_LISTEN || !reusable(o) || !reusable(tp)))
                err = -EADDRINUSE;
    }
    if (!err) {
        tp->laddr = laddr;
        tp->lport = port;
    }
    net_unlock(flags);

    return err;
}

/* Starts the handshake */
static int start_connect(struct tcpcb *tp, uint32_t dst, uint16_t port)
{
    struct socket *so = tp->so;
    struct ip_path path;
    uint32_t laddr;
    int err = ip_route(dst, so->bound_if, &path);

    if (err)
        return err;
    if (path.broadcast)
        return -EACCES;
    laddr = tp->laddr ? tp->laddr : path.src;
    if (tp->lport == 0) {
        tp->lport = inet_pick_port(port_used, laddr);
        if (tp->lport == 0)
            return -EADDRNOTAVAIL;
    }
    if (find_conn(laddr, tp->lport, dst, port) != NULL)
        return -EADDRNOTAVAIL;
    if ((tp->snd.buf == NULL && ring_alloc(&tp->snd)) || (tp->rcv.buf == NULL && ring_alloc(&tp->rcv)))
        return -ENOBUFS;
    tp->laddr = laddr;
    tp->faddr = dst;
    tp->fport = port;
    tp->rcv_nxt = tp->rcv_adv = 0;
    tp->fin_rcvd = 0;
    tp->last_rx = ticks;
    tp->connecting = 1;
    so->err = 0;
    init_send(tp);
    tp->state = T_SYN_SENT;
    send_syn(tp);

    return 0;
}

static int tcp_connect(struct socket *so, const struct sockaddr *addr, size_t len, int mflags)
{
    const struct sockaddr_in *sin = (const struct sockaddr_in *) addr;
    struct tcpcb *tp = so->pcb;
    uint32_t start = ticks, flags, dst;
    int err = in_addr_check(addr, len), again = 0;

    if (err)
        return err;
    dst = sin->sin_addr.s_addr ? sin->sin_addr.s_addr : htonl(INADDR_LOOPBACK);
    flags = net_lock();
    if (tp->state == T_LISTEN) {
        err = -EOPNOTSUPP;
    } else if (tp->state == T_CLOSED && !tp->connecting) {
        /* A connected socket can't be used twice, one whose connect failed can */
        err = tp->fport ? -EISCONN : sin->sin_port == 0 ? -EADDRNOTAVAIL :
              start_connect(tp, dst, sin->sin_port);
    } else if (!tp->connecting) {
        err = -EISCONN;
    } else {
        again = 1;              /* a previous call was interrupted, or didn't block */
    }
    while (!err && (tp->state == T_SYN_SENT || tp->state == T_SYN_RCVD)) {
        if (mflags & MSG_DONTWAIT) {
            err = again ? -EALREADY : -EINPROGRESS;
            break;
        }
        err = sock_wait(so, mflags, start, so->sndtimeo);
        if (err == -EAGAIN)
            err = -EINPROGRESS;
    }
    if (!err) {
        tp->connecting = 0;
        if (tp->state == T_CLOSED) {
            err = sock_error(so);
            if (!err)
                err = -ECONNABORTED;    /* the reason was already read with SO_ERROR */
            tp->fport = 0;
        }
    }
    net_unlock(flags);

    return err;
}

static int tcp_listen(struct socket *so, int backlog)
{
    struct tcpcb *tp = so->pcb;
    uint32_t flags = net_lock();
    int err = 0;

    if (tp->state != T_LISTEN && (tp->state != T_CLOSED || tp->fport != 0))
        err = -EINVAL;
    if (!err && tp->lport == 0) {
        tp->lport = inet_pick_port(port_used, tp->laddr);
        if (tp->lport == 0)
            err = -EADDRINUSE;
    }
    /* SO_REUSEADDR lets two sockets have the same port, not listen on it */
    for (struct tcpcb *o = pcbs; o != NULL && !err; o = o->next)
        if (o != tp && o->state == T_LISTEN && o->lport == tp->lport &&
            (tp->laddr == 0 || o->laddr == 0 || o->laddr == tp->laddr))
            err = -EADDRINUSE;
    if (!err) {
        tp->state = T_LISTEN;
        tp->backlog = MIN(MAX(backlog, 1), SOMAXCONN);
    }
    net_unlock(flags);

    return err;
}

/* First connection ready to be accepted */
static struct tcpcb *first_ready(struct tcpcb *l)
{
    struct tcpcb *tp = l->pending;

    while (tp != NULL && tp->state < T_ESTABLISHED)
        tp = tp->pending_next;

    return tp;
}

static int tcp_accept(struct socket *so, struct socket **out, int mflags)
{
    struct tcpcb *tp = so->pcb, *conn;
    uint32_t start = ticks, flags = net_lock();
    struct socket *cs;
    int err = 0;

    if (tp->state != T_LISTEN)
        err = -EINVAL;
    while (!err && first_ready(tp) == NULL)
        err = sock_wait(so, mflags, start, so->rcvtimeo);
    if (!err) {
        cs = sock_alloc(AF_INET, SOCK_STREAM, IPPROTO_TCP, &tcp_ops);
        if (cs == NULL) {
            err = -ENOMEM;
        } else {
            conn = first_ready(tp);
            leave_listener(conn);
            conn->so = cs;
            cs->pcb = conn;
            cs->ttl = so->ttl;
            cs->options = so->options;
            start_keepalive(conn);
            *out = cs;
        }
    }
    net_unlock(flags);

    return err;
}

static int connected(const struct tcpcb *tp)
{
    return tp->state >= T_ESTABLISHED;
}

static int tcp_getname(struct socket *so, struct sockaddr_storage *ss, int peer)
{
    struct tcpcb *tp = so->pcb;

    if (!peer)
        return in_addr_make(ss, tp->laddr, tp->lport);
    if (!connected(tp))
        return -ENOTCONN;

    return in_addr_make(ss, tp->faddr, tp->fport);
}

/* Whether the process may still queue data */
static int can_send(const struct tcpcb *tp)
{
    return (tp->state == T_ESTABLISHED || tp->state == T_CLOSE_WAIT) && !tp->fin_queued;
}

static ssize_t tcp_send(struct socket *so, const void *buf, size_t n, int mflags,
                        const struct sockaddr *addr, size_t len, struct fdlist **fds)
{
    struct tcpcb *tp = so->pcb;
    const uint8_t *in = buf;
    uint32_t start = ticks, flags = net_lock();
    size_t done = 0;
    int err = 0;

    (void) fds;
    (void) addr; (void) len;    /* ignored on a connection */
    while (done < n) {
        size_t put;

        if (tp->state == T_SYN_SENT || tp->state == T_SYN_RCVD) {
            err = sock_wait(so, mflags, start, so->sndtimeo);
            if (err)
                break;
            continue;
        }
        if (!can_send(tp)) {
            err = sock_error(so);
            if (!err)
                err = tp->state == T_LISTEN || (tp->state == T_CLOSED && tp->fport == 0) ? -ENOTCONN : -EPIPE;
            break;
        }
        put = ring_put(&tp->snd, in + done, n - done);
        if (put > 0) {
            done += put;
            tcp_output(tp, 0);
            continue;
        }
        err = sock_wait(so, mflags, start, so->sndtimeo);
        if (err)
            break;
    }
    net_unlock(flags);

    return done ? (ssize_t) done : err;
}

static ssize_t tcp_recv(struct socket *so, void *buf, size_t n, int mflags,
                        struct sockaddr_storage *from, size_t *fromlen, int *msg_flags, struct fdlist **fds)
{
    struct tcpcb *tp = so->pcb;
    uint32_t start = ticks, flags = net_lock(), win;
    ssize_t ret = 0;

    (void) fds;
    (void) from; (void) fromlen; (void) msg_flags;
    if (tp->state == T_LISTEN || (tp->state == T_CLOSED && tp->fport == 0 && so->err == 0))
        ret = -ENOTCONN;
    while (ret == 0 && n > 0 && tp->rcv.len == 0) {
        if (tp->fin_rcvd || tp->shut_rd)
            goto out;
        ret = sock_error(so);
        if (ret)
            break;
        if (tp->state == T_CLOSED)
            goto out;
        ret = sock_wait(so, mflags, start, so->rcvtimeo);
    }
    if (ret == 0 && n > 0) {
        ret = (ssize_t) ring_peek(&tp->rcv, 0, buf, n);
        if (!(mflags & MSG_PEEK)) {
            ring_drop(&tp->rcv, (size_t) ret);
            /* Tell the peer about the room made, when it's worth a segment */
            if (tp->state >= T_ESTABLISHED && !tp->fin_rcvd) {
                win = rcv_window(tp);
                if (tp->rcv_nxt + win - tp->rcv_adv >= MIN(2u * tp->mss, RING_SIZE / 2))
                    send_ack(tp);
            }
        }
    }
out:
    net_unlock(flags);

    return ret;
}

static int tcp_poll(struct socket *so)
{
    struct tcpcb *tp = so->pcb;
    int revents = 0;

    switch (tp->state) {
    case T_LISTEN:
        return first_ready(tp) != NULL ? POLLIN : 0;
    case T_SYN_SENT:
    case T_SYN_RCVD:
        return 0;
    case T_CLOSED:
        return POLLOUT | POLLHUP | (tp->fport != 0 ? POLLIN : 0);
    default:
        break;
    }
    if (tp->rcv.len > 0 || tp->fin_rcvd || tp->shut_rd)
        revents |= POLLIN;
    if (!can_send(tp))
        revents |= POLLOUT | (tp->fin_rcvd ? POLLHUP : 0);
    else if (ring_space(&tp->snd) >= RING_SIZE / 4)
        revents |= POLLOUT;

    return revents;
}

/* No more data from the process: a FIN goes after what is queued */
static void queue_fin(struct tcpcb *tp)
{
    if (tp->state == T_ESTABLISHED)
        tp->state = T_FIN_WAIT_1;
    else if (tp->state == T_CLOSE_WAIT)
        tp->state = T_LAST_ACK;
    else if (tp->state != T_SYN_RCVD)
        return;
    tp->fin_queued = 1;
    tcp_output(tp, 0);
}

static int tcp_shutdown(struct socket *so, int how)
{
    struct tcpcb *tp = so->pcb;
    uint32_t flags = net_lock();
    int err = connected(tp) ? 0 : -ENOTCONN;

    if (!err) {
        if (how != SHUT_WR)
            tp->shut_rd = 1;
        if (how != SHUT_RD)
            queue_fin(tp);
        sock_wake(so);
    }
    net_unlock(flags);

    return err;
}

static void tcp_close(struct socket *so)
{
    struct tcpcb *tp = so->pcb;
    uint32_t flags = net_lock();

    tp->reuse = reusable(tp);
    tp->so = NULL;
    switch (tp->state) {
    case T_LISTEN:
        while (tp->pending != NULL)
            tcp_abort(tp->pending, 0);
        __fallthrough;
    case T_CLOSED:
    case T_SYN_SENT:
        tcp_free(tp);
        break;
    default:
        if (tp->rcv.len > 0 || (so->options & SOPT_LINGER0)) {
            /* The peer must know that not everything was read */
            tcp_abort(tp, 0);
            break;
        }
        timer_cancel(&tp->life);        /* keepalive */
        if (tp->state == T_TIME_WAIT)
            timer_set(&tp->life, TIME_WAIT_TIME, life_timeout, tp);
        else if (tp->state == T_FIN_WAIT_2)
            timer_set(&tp->life, FIN_WAIT_2_TIME, life_timeout, tp);
        ring_free(&tp->rcv);
        queue_fin(tp);
        break;
    }
    net_unlock(flags);
}

static int tcp_setsockopt(struct socket *so, int level, int name, const void *val, size_t len)
{
    struct tcpcb *tp = so->pcb;
    uint32_t flags;
    int n, err = 0;

    if (level != IPPROTO_TCP && !(level == SOL_SOCKET && name == SO_KEEPALIVE))
        return inet_setsockopt(so, level, name, val, len);
    if (len < sizeof(n))
        return -EINVAL;
    memcpy(&n, val, sizeof(n));
    flags = net_lock();
    if (level == SOL_SOCKET) {
        start_keepalive(tp);    /* the flag is already set */
    } else if (name == TCP_NODELAY) {
        tp->nodelay = n != 0;
        if (n)
            tcp_output(tp, 0);
    } else if (name == TCP_KEEPIDLE || name == TCP_KEEPINTVL || name == TCP_KEEPCNT) {
        if (n < 1 || n > 32767) {
            err = -EINVAL;
        } else if (name == TCP_KEEPIDLE) {
            tp->keepidle = (uint32_t) n * BUTOS_HZ;
            start_keepalive(tp);
        } else if (name == TCP_KEEPINTVL) {
            tp->keepintvl = (uint32_t) n * BUTOS_HZ;
        } else {
            tp->keepcnt = n;
        }
    } else {
        err = -ENOPROTOOPT;
    }
    net_unlock(flags);

    return err;
}

static int tcp_getsockopt(struct socket *so, int level, int name, void *val, size_t *len)
{
    struct tcpcb *tp = so->pcb;
    int n;

    if (level == SOL_SOCKET && name == SO_ACCEPTCONN)
        n = tp->state == T_LISTEN;
    else if (level != IPPROTO_TCP)
        return inet_getsockopt(so, level, name, val, len);
    else if (name == TCP_NODELAY)
        n = tp->nodelay;
    else if (name == TCP_MAXSEG)
        n = tp->mss;
    else if (name == TCP_KEEPIDLE)
        n = (int) (tp->keepidle / BUTOS_HZ);
    else if (name == TCP_KEEPINTVL)
        n = (int) (tp->keepintvl / BUTOS_HZ);
    else if (name == TCP_KEEPCNT)
        n = tp->keepcnt;
    else
        return -ENOPROTOOPT;
    *len = MIN(*len, sizeof(n));
    memcpy(val, &n, *len);

    return 0;
}

static int tcp_ioctl(struct socket *so, unsigned long request, unsigned long arg)
{
    struct tcpcb *tp = so->pcb;
    int n;

    if (request == FIONREAD)
        n = (int) tp->rcv.len;
    else if (request == TIOCOUTQ)
        n = (int) tp->snd.len;
    else
        return netif_ioctl(request, arg);

    return copy_to_user((void *) arg, &n, sizeof(n));
}

const struct sock_ops tcp_ops = {
    .create = tcp_create,
    .bind = tcp_bind,
    .connect = tcp_connect,
    .listen = tcp_listen,
    .accept = tcp_accept,
    .getname = tcp_getname,
    .send = tcp_send,
    .recv = tcp_recv,
    .poll = tcp_poll,
    .shutdown = tcp_shutdown,
    .setsockopt = tcp_setsockopt,
    .getsockopt = tcp_getsockopt,
    .ioctl = tcp_ioctl,
    .close = tcp_close,
};

void tcp_show(net_print_t out, void *ctx)
{
    char local[24], remote[24];

    out(ctx, "%-22s %-22s %-11s %6s %6s %6s %5s\n", "Local", "Remote", "State", "SendQ", "RecvQ", "Cwnd", "Rto");
    for (struct tcpcb *tp = pcbs; tp != NULL; tp = tp->next) {
        if (tp->state == T_CLOSED && tp->lport == 0)
            continue;
        out(ctx, "%-22s %-22s %-11s %6u %6u %6u %5u\n", inet_format(local, tp->laddr, tp->lport),
            inet_format(remote, tp->faddr, tp->fport), state_names[tp->state], (unsigned) tp->snd.len,
            (unsigned) tp->rcv.len, tp->cwnd, tp->rto * (1000 / BUTOS_HZ));
    }
}
