/* bc_host_posix.c - POSIX host (Linux, macOS): the practice room. Sockets,
 * poll(), monotonic clock, files under $BOINGCAST_STORE (default
 * ~/.boingcast). For tests and for trying the core against receivers from a
 * PC before the same core goes out on a real Amiga. Two test hooks let it
 * play a bad network on demand. */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../bc_host.h"
#include "../../core/bc_rng.h"
#include "../../crypto/bc_hash.h"
#include "../../net/bc_mdns.h"

#define QMAX (256 * 1024)               /* per-connection TCP send queue */

typedef struct tcpslot {
    int fd;
    bc_bool connecting, close_after_flush;
    bc_bool broken;             /* the queue overflowed: reported as lost at the next poll */
    uint8_t *q;
    size_t qlen;
} tcpslot;

struct bc_host {
    bc_io io;
    bc_env env;
    bc_sender *s;
    tcpslot tcp[BC_TCP_COUNT];
    int udp[BC_UDP_COUNT];
    int listen_fd;                          /* Google Cast: the receiver fetches the stream here */
    bc_kernels k;
    bc_rng rng;
    char store[512];
    bc_host_search *search;                 /* a receiver search to wake up for */
    unsigned long udp_failed;
    unsigned long fail_every, audio_sent;   /* test hook: BOINGCAST_FAIL_AUDIO_EVERY */
    unsigned long slow_us;                  /* test hook: BOINGCAST_SLOW_AUDIO_US (a slow link) */
};

/* Ctrl-C lands here; bc_host_poll() reports it. */
static volatile sig_atomic_t g_break;
static void on_sigint(int sig) { (void)sig; g_break = 1; }

static void nonblock(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }

static struct sockaddr_in sin_of(uint32_t addr, uint16_t port)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(addr);
    a.sin_port = htons(port);
    return a;
}

/* ---- io seam ---- */

/* Close a channel on the spot and drop whatever was still queued. */
static void tcp_close_now(bc_host *h, bc_tcp ch)
{
    tcpslot *t = &h->tcp[ch];
    if (t->fd >= 0)
        close(t->fd);
    t->fd = -1;
    t->connecting = t->close_after_flush = t->broken = BC_FALSE;
    t->qlen = 0;
}

/* Non-blocking connect with TCP_NODELAY; bc_host_poll() sees it finish. */
static void io_tcp_connect(void *c, bc_tcp ch, uint32_t addr, uint16_t port)
{
    bc_host *h = (bc_host *)c;
    tcpslot *t = &h->tcp[ch];
    struct sockaddr_in a = sin_of(addr, port);
    int one = 1;
    tcp_close_now(h, ch);
    t->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (t->fd < 0) {
        if (h->s) bc_sender_on_tcp_failed(h->s, ch, "cannot create a socket");
        return;
    }
    setsockopt(t->fd, IPPROTO_TCP, 1 /* TCP_NODELAY */, &one, sizeof one);
    nonblock(t->fd);
    if (connect(t->fd, (struct sockaddr *)&a, sizeof a) < 0 && errno != EINPROGRESS) {
        tcp_close_now(h, ch);
        if (h->s) bc_sender_on_tcp_failed(h->s, ch, "connection failed");
        return;
    }
    t->connecting = BC_TRUE;
}

/* Push the queue out as far as the socket takes it, then close if a
 * flushing close was asked for and the queue ran dry. */
static void flush_tcp(bc_host *h, bc_tcp ch)
{
    tcpslot *t = &h->tcp[ch];
    while (t->fd >= 0 && !t->connecting && t->qlen) {
        ssize_t n = send(t->fd, t->q, t->qlen, MSG_NOSIGNAL);
        if (n <= 0)
            break;
        memmove(t->q, t->q + n, t->qlen - (size_t)n);
        t->qlen -= (size_t)n;
    }
    if (t->fd >= 0 && t->close_after_flush && t->qlen == 0)
        tcp_close_now(h, ch);
}

/* Append to the queue (silently dropped past QMAX) and try to flush. */
static void io_tcp_send(void *c, bc_tcp ch, const uint8_t *d, size_t n)
{
    bc_host *h = (bc_host *)c;
    tcpslot *t = &h->tcp[ch];
    if (t->fd < 0 || t->broken)
        return;
    if (t->qlen + n > QMAX) {           /* a stream with a hole is worse than none */
        t->broken = BC_TRUE;
        return;
    }
    memcpy(t->q + t->qlen, d, n);
    t->qlen += n;
    flush_tcp(h, ch);
}

static void io_tcp_close(void *c, bc_tcp ch, bc_bool flush)
{
    bc_host *h = (bc_host *)c;
    if (h->tcp[ch].fd < 0)
        return;
    if (flush && h->tcp[ch].qlen) {
        h->tcp[ch].close_after_flush = BC_TRUE;
        flush_tcp(h, ch);
    } else {
        tcp_close_now(h, ch);
    }
}

/* Fresh UDP socket on any free port; returns the port, 0 on failure. */
static uint16_t io_udp_bind(void *c, bc_udp s)
{
    bc_host *h = (bc_host *)c;
    struct sockaddr_in a = sin_of(INADDR_ANY, 0);
    socklen_t al = sizeof a;
    if (h->udp[s] >= 0)
        close(h->udp[s]);
    h->udp[s] = socket(AF_INET, SOCK_DGRAM, 0);
    if (h->udp[s] < 0)
        return 0;
    if (bind(h->udp[s], (struct sockaddr *)&a, sizeof a) < 0 ||
        getsockname(h->udp[s], (struct sockaddr *)&a, &al) < 0) {
        close(h->udp[s]);
        h->udp[s] = -1;
        return 0;
    }
    nonblock(h->udp[s]);
    return ntohs(a.sin_port);
}

/* Same policy as the Amiga host: one more try (after up to 5 ms of waiting
 * for room) for an audio packet when the send queue is full, then count it.
 * BOINGCAST_FAIL_AUDIO_EVERY=n makes every n-th audio send fail for good, so
 * the tests can see the count; BOINGCAST_SLOW_AUDIO_US sleeps before each
 * audio send to fake a slow link. */
static void io_udp_send(void *c, bc_udp s, const bc_endpoint *to, const uint8_t *d, size_t n)
{
    bc_host *h = (bc_host *)c;
    struct sockaddr_in a = sin_of(to->addr, to->port);
    int fd = h->udp[s];
    if (fd < 0) return;
    if (s == BC_UDP_AUDIO && h->slow_us)
        usleep((useconds_t)h->slow_us);
    if (s == BC_UDP_AUDIO && h->fail_every && ++h->audio_sent % h->fail_every == 0) {
        h->udp_failed++;
        return;
    }
    if (sendto(fd, d, n, 0, (struct sockaddr *)&a, sizeof a) >= 0) return;
    if (s == BC_UDP_AUDIO && (errno == EWOULDBLOCK || errno == EAGAIN || errno == ENOBUFS)) {
        struct pollfd p;
        p.fd = fd;
        p.events = POLLOUT;
        if (poll(&p, 1, 5) > 0 && sendto(fd, d, n, 0, (struct sockaddr *)&a, sizeof a) >= 0)
            return;
    }
    h->udp_failed++;
}

unsigned long bc_host_udp_failed(const bc_host *h) { return h->udp_failed; }

/* Listening socket on a free port (Google Cast fetches the stream from
 * us); returns the port, 0 on failure. */
static uint16_t io_tcp_listen(void *c)
{
    bc_host *h = (bc_host *)c;
    struct sockaddr_in a = sin_of(INADDR_ANY, 0);
    socklen_t al = sizeof a;
    if (h->listen_fd >= 0) close(h->listen_fd);
    h->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (h->listen_fd < 0) return 0;
    if (bind(h->listen_fd, (struct sockaddr *)&a, sizeof a) < 0 || listen(h->listen_fd, 4) < 0 ||
        getsockname(h->listen_fd, (struct sockaddr *)&a, &al) < 0) {
        close(h->listen_fd);
        h->listen_fd = -1;
        return 0;
    }
    nonblock(h->listen_fd);
    return ntohs(a.sin_port);
}

static void io_tcp_unlisten(void *c)
{
    bc_host *h = (bc_host *)c;
    if (h->listen_fd >= 0) close(h->listen_fd);
    h->listen_fd = -1;
}

static size_t io_tcp_queued(void *c, bc_tcp ch) { return ((bc_host *)c)->tcp[ch].qlen; }

static void io_udp_close(void *c, bc_udp s)
{
    bc_host *h = (bc_host *)c;
    if (h->udp[s] >= 0)
        close(h->udp[s]);
    h->udp[s] = -1;
}

/* ---- env seam ---- */

static uint64_t env_now_us(void *c)
{
    struct timespec ts;
    (void)c;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000UL + (uint64_t)ts.tv_nsec / 1000;
}

/* Wall clock as 64-bit NTP: seconds since 1900 (0x83AA7E80 = 70 years of
 * them) in the high word, the fraction in the low word. */
static uint64_t env_ntp_now(void *c)
{
    struct timespec ts;
    (void)c;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (((uint64_t)ts.tv_sec + 0x83AA7E80UL) << 32) |
           (((uint64_t)(ts.tv_nsec / 1000) << 32) / 1000000UL);
}

static void env_random(void *c, uint8_t *out, size_t len)
{
    bc_host *h = (bc_host *)c;
    bc_rng_bytes(&h->rng, out, len);
}

/* Info and worse to stderr; debug chatter only with BOINGCAST_DEBUG set. */
static void env_log(void *c, bc_log_level lv, const char *text)
{
    (void)c;
    if (lv <= BC_LOG_INFO || getenv("BOINGCAST_DEBUG"))
        fprintf(stderr, "%s%s\n", lv == BC_LOG_ERROR ? "error: " : lv == BC_LOG_WARN ? "warning: " : "", text);
}

static void store_path(bc_host *h, const char *name, char *out, size_t cap)
{
    snprintf(out, cap, "%s/%s", h->store, name);
}

static long env_store_get(void *c, const char *name, uint8_t *buf, size_t cap)
{
    char p[600];
    FILE *f;
    long n;
    store_path((bc_host *)c, name, p, sizeof p);
    f = fopen(p, "rb");
    if (!f)
        return -1;
    n = (long)fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

/* Write to name.tmp, then rename() over the old file: a crash mid-write
 * never leaves half a credential behind. */
static int env_store_put(void *c, const char *name, const uint8_t *d, size_t n)
{
    bc_host *h = (bc_host *)c;
    char p[600], tmp[620];
    FILE *f;
    mkdir(h->store, 0700);
    store_path(h, name, p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    f = fopen(tmp, "wb");
    if (!f)
        return -1;
    if (fwrite(d, 1, n, f) != n) { fclose(f); return -1; }
    fclose(f);
    return rename(tmp, p);
}

static void *env_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void env_free(void *c, void *p) { (void)c; free(p); }

/* ---- host ---- */

/* /dev/urandom, or as a last resort the clock smeared over the buffer. */
void bc_host_entropy(bc_host *h, uint8_t *out, size_t len)
{
    FILE *f = fopen("/dev/urandom", "rb");
    (void)h;
    if (!f || fread(out, 1, len, f) != len) {
        size_t i;
        uint64_t t = env_now_us(NULL);
        for (i = 0; i < len; i++)
            out[i] = (uint8_t)(t >> (8 * (i & 7)));
    }
    if (f)
        fclose(f);
}

/* Read the test hooks, set up the channels, pick and self-test the crypto
 * kernels, seed the RNG, find the store and fill in both seams. */
bc_host *bc_host_open(char *err, size_t errcap)
{
    bc_host *h = (bc_host *)calloc(1, sizeof *h);
    uint8_t seed[48];
    const char *st = getenv("BOINGCAST_STORE"), *home = getenv("HOME");
    int i;
    if (!h) {
        snprintf(err, errcap, "out of memory");
        return NULL;
    }
    if (getenv("BOINGCAST_SLOW_AUDIO_US"))
        h->slow_us = strtoul(getenv("BOINGCAST_SLOW_AUDIO_US"), NULL, 10);
    if (getenv("BOINGCAST_FAIL_AUDIO_EVERY"))
        h->fail_every = strtoul(getenv("BOINGCAST_FAIL_AUDIO_EVERY"), NULL, 10);
    for (i = 0; i < BC_TCP_COUNT; i++) {
        h->tcp[i].fd = -1;
        h->tcp[i].q = (uint8_t *)malloc(QMAX);
        if (!h->tcp[i].q) {
            snprintf(err, errcap, "out of memory");
            while (i-- > 0) free(h->tcp[i].q);
            free(h);
            return NULL;
        }
    }
    for (i = 0; i < BC_UDP_COUNT; i++)
        h->udp[i] = -1;
    h->listen_fd = -1;
    bc_dispatch_set_clock(env_now_us, h);
    {
        int krc = bc_kernels_select(&h->k, BC_T_COUNT);
        int hrc = krc ? 0 : bc_hash_selftest();
        if (krc || hrc) {
            snprintf(err, errcap, "crypto self-test failed: %s",
                     krc ? bc_kernels_missing(&h->k)
                         : hrc == -1 ? "SHA-512" : hrc == -2 ? "X25519" : "Ed25519");
            for (i = 0; i < BC_TCP_COUNT; i++)
                free(h->tcp[i].q);
            free(h);
            return NULL;
        }
    }
    bc_host_entropy(h, seed, sizeof seed);
    bc_rng_seed(&h->rng, &h->k, seed, sizeof seed);
    if (st)
        snprintf(h->store, sizeof h->store, "%s", st);
    else
        snprintf(h->store, sizeof h->store, "%s/.boingcast", home ? home : ".");
    h->io.ctx = h;
    h->io.tcp_connect = io_tcp_connect;
    h->io.tcp_send = io_tcp_send;
    h->io.tcp_close = io_tcp_close;
    h->io.udp_bind = io_udp_bind;
    h->io.udp_send = io_udp_send;
    h->io.udp_close = io_udp_close;
    h->io.tcp_listen = io_tcp_listen;
    h->io.tcp_unlisten = io_tcp_unlisten;
    h->io.tcp_queued = io_tcp_queued;
    h->env.ctx = h;
    h->env.now_us = env_now_us;
    h->env.ntp_now = env_ntp_now;
    h->env.random = env_random;
    h->env.log = env_log;
    h->env.store_get = env_store_get;
    h->env.store_put = env_store_put;
    h->env.alloc = env_alloc;
    h->env.free = env_free;
    signal(SIGINT, on_sigint);
    signal(SIGPIPE, SIG_IGN);
    return h;
}

void bc_host_close(bc_host *h)
{
    int i;
    if (!h)
        return;
    if (h->search) bc_host_search_stop(h, h->search);
    for (i = 0; i < BC_TCP_COUNT; i++) {
        tcp_close_now(h, (bc_tcp)i);
        free(h->tcp[i].q);
    }
    for (i = 0; i < BC_UDP_COUNT; i++)
        io_udp_close(h, (bc_udp)i);
    io_tcp_unlisten(h);
    free(h);
}

const bc_io *bc_host_io(bc_host *h) { return &h->io; }
const bc_env *bc_host_env(bc_host *h) { return &h->env; }
void bc_host_attach(bc_host *h, bc_sender *s) { h->s = s; }
void bc_host_set_wait_signals(bc_host *h, uint32_t mask) { (void)h; (void)mask; }
uint32_t bc_host_signals(bc_host *h) { (void)h; return 0; }
void bc_host_publish_ring(bc_host *h, bc_ring *ring) { (void)h; (void)ring; }
void bc_host_hold_ring(bc_host *h, bc_bool hold) { (void)h; (void)hold; }
void bc_host_publish_mirror(bc_host *h, bc_ring *ring) { (void)h; (void)ring; }

const bc_kernels *bc_host_kernels(bc_host *h) { return &h->k; }

static bc_endpoint ep_of(const struct sockaddr_in *a)
{
    bc_endpoint e;
    e.addr = ntohl(a->sin_addr.s_addr);
    e.port = ntohs(a->sin_port);
    return e;
}

/* One poll() over every open TCP channel, UDP socket and the listener
 * (map: < 100 TCP, 100 + n UDP, 200 the listener), rounded up to whole ms
 * (100 ms when there is no deadline), then hand each event to the sender:
 * accepted connections, finished connects, data, hangups and datagrams. */
int bc_host_poll(bc_host *h, long timeout_us)
{
    struct pollfd p[BC_TCP_COUNT + BC_UDP_COUNT + 2];
    int map[BC_TCP_COUNT + BC_UDP_COUNT + 2], n = 0, i, r;
    uint8_t buf[65536];

    for (i = 0; i < BC_TCP_COUNT; i++)     /* a queue that overflowed: the connection is lost */
        if (h->tcp[i].fd >= 0 && h->tcp[i].broken) {
            tcp_close_now(h, (bc_tcp)i);
            if (h->s) bc_sender_on_tcp_closed(h->s, (bc_tcp)i, "send queue full");
            return 0;
        }
    for (i = 0; i < BC_TCP_COUNT; i++) {
        tcpslot *t = &h->tcp[i];
        if (t->fd < 0) continue;
        p[n].fd = t->fd;
        p[n].events = (short)(POLLIN | ((t->connecting || t->qlen) ? POLLOUT : 0));
        map[n++] = i;
    }
    for (i = 0; i < BC_UDP_COUNT; i++) {
        if (h->udp[i] < 0) continue;
        p[n].fd = h->udp[i];
        p[n].events = POLLIN;
        map[n++] = 100 + i;
    }
    if (h->listen_fd >= 0) {
        p[n].fd = h->listen_fd;
        p[n].events = POLLIN;
        map[n++] = 200;
    }
    if (h->search) {                        /* only to wake up: bc_host_search_step reads it */
        p[n].fd = (int)h->search->fd;
        p[n].events = POLLIN;
        map[n++] = 201;
    }
    r = poll(p, (nfds_t)n, timeout_us < 0 ? 100 : (int)((timeout_us + 999) / 1000));
    if (g_break)
        return 1;
    if (r <= 0)
        return 0;
    for (i = 0; i < n; i++) {
        if (!p[i].revents || map[i] == 201) continue;
        if (map[i] == 200) {                /* a receiver connects to us */
            struct sockaddr_in pa, la;
            socklen_t pl = sizeof pa, ll = sizeof la;
            int fd = h->listen_fd >= 0 ? accept(h->listen_fd, (struct sockaddr *)&pa, &pl) : -1, k;
            if (fd < 0) continue;
            for (k = BC_TCP_HTTP0; k <= BC_TCP_HTTP2 && h->tcp[k].fd >= 0; k++) ;
            if (k > BC_TCP_HTTP2) { close(fd); continue; }
            nonblock(fd);
            h->tcp[k].fd = fd;
            h->tcp[k].connecting = h->tcp[k].close_after_flush = BC_FALSE;
            h->tcp[k].qlen = 0;
            getsockname(fd, (struct sockaddr *)&la, &ll);
            {
                bc_endpoint l = ep_of(&la), pe = ep_of(&pa);
                if (h->s) bc_sender_on_tcp_connected(h->s, (bc_tcp)k, &l, &pe);
            }
            continue;
        }
        if (map[i] < 100) {
            bc_tcp ch = (bc_tcp)map[i];
            tcpslot *t = &h->tcp[ch];
            if (t->fd != p[i].fd) continue;        /* closed meanwhile */
            if (t->connecting && (p[i].revents & (POLLOUT | POLLERR | POLLHUP))) {
                int e = 0;
                socklen_t el = sizeof e;
                struct sockaddr_in la, pa;
                socklen_t ll = sizeof la, pl = sizeof pa;
                getsockopt(t->fd, SOL_SOCKET, SO_ERROR, &e, &el);
                t->connecting = BC_FALSE;
                if (e) {
                    tcp_close_now(h, ch);
                    if (h->s) bc_sender_on_tcp_failed(h->s, ch, strerror(e));
                    continue;
                }
                getsockname(t->fd, (struct sockaddr *)&la, &ll);
                getpeername(t->fd, (struct sockaddr *)&pa, &pl);
                {
                    bc_endpoint l = ep_of(&la), pe = ep_of(&pa);
                    if (h->s) bc_sender_on_tcp_connected(h->s, ch, &l, &pe);
                }
                flush_tcp(h, ch);
                continue;
            }
            if (p[i].revents & POLLOUT)
                flush_tcp(h, ch);
            if (t->fd >= 0 && (p[i].revents & (POLLIN | POLLHUP | POLLERR))) {
                ssize_t got = recv(t->fd, buf, sizeof buf, 0);
                if (got > 0) {
                    if (h->s) bc_sender_on_tcp_data(h->s, ch, buf, (size_t)got);
                } else if (got == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
                    const char *why = got == 0 ? NULL : strerror(errno);
                    tcp_close_now(h, ch);
                    if (h->s) bc_sender_on_tcp_closed(h->s, ch, why);
                }
            }
        } else {
            bc_udp us = (bc_udp)(map[i] - 100);
            for (;;) {
                struct sockaddr_in from;
                socklen_t fl = sizeof from;
                ssize_t got;
                if (h->udp[us] < 0) break;
                got = recvfrom(h->udp[us], buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
                if (got <= 0) break;
                {
                    bc_endpoint f = ep_of(&from);
                    if (h->s) bc_sender_on_udp(h->s, us, buf, (size_t)got, &f);
                }
            }
        }
    }
    return g_break ? 1 : 0;
}

int bc_host_resolve(bc_host *h, const char *name, uint32_t *addr)
{
    struct addrinfo hints, *res;
    (void)h;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    if (getaddrinfo(name, NULL, &hints, &res) != 0)
        return -1;
    *addr = ntohl(((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(res);
    return 0;
}

void bc_host_print(bc_host *h, const char *text)
{
    (void)h;
    fputs(text, stdout);
    fflush(stdout);
}

int bc_host_read_line(bc_host *h, const char *prompt, char *buf, size_t cap)
{
    size_t n;
    bc_host_print(h, prompt);
    if (!fgets(buf, (int)cap, stdin))
        return -1;
    n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = 0;
    return (int)n;
}

/* ---- mDNS sockets: the plumbing bc_mdns_browse.inc expects ---- */

#define SOCK int
#define BAD_SOCK (-1)
static int sock_udp(void) { return socket(AF_INET, SOCK_DGRAM, 0); }
static void sock_close(int fd) { close(fd); }
static void sock_reuse(int fd)
{
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
}
static int sock_bind(int fd, uint16_t port)
{
    struct sockaddr_in a = sin_of(INADDR_ANY, port);
    return bind(fd, (struct sockaddr *)&a, sizeof a);
}
static int sock_join(int fd)
{
    struct ip_mreq m;
    unsigned char ttl = 255;
    m.imr_multiaddr.s_addr = htonl(0xE00000FBUL);
    m.imr_interface.s_addr = htonl(INADDR_ANY);
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    return setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m);
}
static void sock_sendto(int fd, uint32_t addr, uint16_t port, const uint8_t *d, size_t n)
{
    struct sockaddr_in a = sin_of(addr, port);
    sendto(fd, d, n, 0, (struct sockaddr *)&a, sizeof a);
}
static long sock_recv(int fd, uint8_t *buf, size_t cap, long timeout_ms)
{
    struct pollfd p;
    if (timeout_ms <= 0) return (long)recv(fd, buf, cap, 0);
    p.fd = fd;
    p.events = POLLIN;
    if (poll(&p, 1, (int)timeout_ms) <= 0) return -1;
    return (long)recv(fd, buf, cap, 0);
}
static uint32_t now_ms(bc_host *h) { return (uint32_t)(env_now_us(h) / 1000); }

#include "../bc_mdns_browse.inc"
