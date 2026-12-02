/* bc_mdns_browse.inc - the receiver radar, written once and #included by
 * both hosts like a shared effect routine. The including file defines:
 * SOCK, BAD_SOCK, sock_udp(), sock_close(), sock_reuse(), sock_bind(port),
 * sock_join(), sock_sendto(addr, port, data, len), nonblock(),
 * sock_recv(buf, cap, timeout_ms) -> len or -1 (timeout 0: what is there),
 * now_ms(h) -> uint32_t, and has bc_host_search *search in struct bc_host. */

/* Pack up to 8 questions into one mDNS query and fire it off; when they do
 * not all fit the packet, as many as do. qu sets the unicast-response bit.
 * Returns how many went out. */

static int browse_query(SOCK fd, uint32_t addr, uint16_t port, bc_bool qu,
                        const char *const *names, const uint16_t *types, int n)
{
    bc_mdns_question q[8];
    uint8_t pkt[512];
    size_t len = 0;
    int i;
    for (i = 0; i < n && i < 8; i++) { q[i].name = names[i]; q[i].type = types[i]; }
    while (i > 0 && !(len = bc_mdns_build_query(pkt, sizeof pkt, q, i, qu))) i--;
    if (len) sock_sendto(fd, addr, port, pkt, len);
    return len ? i : 0;
}

static const char *const browse_svc[3] = { BC_MDNS_RAOP, BC_MDNS_AIRPLAY, BC_MDNS_CAST };
static const uint16_t browse_ptr[3] = { BC_MDNS_PTR, BC_MDNS_PTR, BC_MDNS_PTR };

/* Open the socket and ask for RAOP, AirPlay and Cast PTRs: join the
 * multicast group if the stack lets us, else fall back to a one-shot query
 * from a free port, or ask server directly. */
int bc_host_search_start(bc_host *h, bc_host_search *s, long window_ms, uint32_t server,
                         uint16_t port, bc_mdns_catalog *cat)
{
    SOCK fd = sock_udp();
    memset(s, 0, sizeof *s);
    s->fd = -1;
    if (fd == BAD_SOCK) return -1;
    s->cat = cat;
    s->window = (uint32_t)window_ms;
    s->direct = server != 0;
    s->qu = BC_TRUE;
    s->dst = server ? server : 0xE00000FBUL;         /* 224.0.0.251 */
    s->dport = server ? port : 5353;
    if (!server) {
        sock_reuse(fd);
        if (sock_bind(fd, 5353) == 0 && sock_join(fd) == 0) {
            s->joined = BC_TRUE;
            s->qu = BC_FALSE;
        } else {
            sock_close(fd);
            fd = sock_udp();
            if (fd == BAD_SOCK) return -1;
            sock_bind(fd, 0);
        }
    } else {
        sock_bind(fd, 0);
    }
    nonblock(fd);                       /* a step never waits longer than asked */
    s->fd = (long)fd;
    s->running = BC_TRUE;
    s->start = now_ms(h);
    if (!h->search) h->search = s;
    browse_query(fd, s->dst, s->dport, s->qu, browse_svc, browse_ptr, 3);
    return 0;
}

void bc_host_search_stop(bc_host *h, bc_host_search *s)
{
    if (h->search == s) h->search = NULL;
    if (!s->running) return;
    s->running = BC_FALSE;
    sock_close((SOCK)s->fd);
    s->fd = -1;
}

/* One turn: a handful of packets at most (a chatty network must not hold
 * the caller up), one re-ask a third of the way in for slow responders, and
 * a question for every SRV target that still lacks an A record. */
int bc_host_search_step(bc_host *h, bc_host_search *s, long wait_ms)
{
    static uint8_t buf[9000];
    const char *hosts[3 * BC_MDNS_SERVICES], *ask[8];
    uint16_t at[8];
    uint32_t t;
    int i, nh;
    long n;
    if (!s->running) return 0;
    t = now_ms(h) - s->start;
    if (t >= s->window) { bc_host_search_stop(h, s); return 0; }
    if (!s->sent_again && t > s->window / 3) {
        browse_query((SOCK)s->fd, s->dst, s->dport, s->qu, browse_svc, browse_ptr, 3);
        s->sent_again = BC_TRUE;
    }
    if (wait_ms > (long)(s->window - t)) wait_ms = (long)(s->window - t);
    for (i = 0; i < 8; i++) {
        n = sock_recv((SOCK)s->fd, buf, sizeof buf, i ? 0 : wait_ms);
        if (n <= 0) break;
        if (bc_mdns_is_response(buf, (size_t)n))
            bc_mdns_catalog_add_message(s->cat, buf, (size_t)n);
    }
    t = now_ms(h) - s->start;
    nh = bc_mdns_unresolved(s->cat, hosts, 3 * BC_MDNS_SERVICES);
    if (nh && (!s->last_a || t - s->last_a > 300)) {
        /* up to 8 per round, taking turns: a host that never answers must
         * not keep the others from being asked */
        int k = s->a_next % nh, m = nh < 8 ? nh : 8;
        for (i = 0; i < m; i++) { ask[i] = hosts[(k + i) % nh]; at[i] = BC_MDNS_A; }
        m = browse_query((SOCK)s->fd, s->dst, s->dport, s->qu, ask, at, m);
        s->a_next = (uint16_t)((k + (m ? m : 1)) % nh);
        s->last_a = t ? t : 1;
    }
    return 1;
}

const char *bc_host_search_how(const bc_host_search *s)
{
    return s->direct ? "direct query" : s->joined ? "multicast" : "one-shot query (no multicast join)";
}
