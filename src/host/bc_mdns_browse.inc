/* bc_mdns_browse.inc - the receiver radar, written once and #included by
 * both hosts like a shared effect routine. The including file defines:
 * SOCK, BAD_SOCK, sock_udp(), sock_close(), sock_reuse(), sock_bind(port),
 * sock_join(), sock_sendto(addr, port, data, len),
 * sock_recv(buf, cap, timeout_ms) -> len or -1, now_ms(). */

/* Pack up to 8 questions into one mDNS query and fire it off. qu sets the
 * unicast-response bit. */

static void browse_query(SOCK fd, uint32_t addr, uint16_t port, bc_bool qu,
                         const char *const *names, const uint16_t *types, int n)
{
    bc_mdns_question q[8];
    uint8_t pkt[512];
    size_t len;
    int i;
    for (i = 0; i < n && i < 8; i++) { q[i].name = names[i]; q[i].type = types[i]; }
    len = bc_mdns_build_query(pkt, sizeof pkt, q, i, qu);
    if (len) sock_sendto(fd, addr, port, pkt, len);
}

/* The browse loop: join the multicast group if the stack lets us (else
 * fall back to a one-shot query from a free port, or ask server directly),
 * ask for RAOP, AirPlay and Cast PTRs, listen in 100 ms slices until the
 * window closes, re-ask once a third of the way in and chase SRV targets
 * that still lack an A record. */
int bc_host_mdns_browse(bc_host *h, long window_ms, uint32_t server, uint16_t port,
                        bc_mdns_catalog *cat, char *how, size_t howcap)
{
    static const char *const svc[3] = { BC_MDNS_RAOP, BC_MDNS_AIRPLAY, BC_MDNS_CAST };
    static const uint16_t ptr[3] = { BC_MDNS_PTR, BC_MDNS_PTR, BC_MDNS_PTR };
    static uint8_t buf[9000];
    static bc_mdns_receiver rs[8];
    SOCK fd = sock_udp();
    bc_bool joined = BC_FALSE, qu = BC_TRUE;
    uint32_t dst = server ? server : 0xE00000FBUL;   /* 224.0.0.251 */
    uint16_t dport = server ? port : 5353;
    long start = now_ms(), sent_again = 0, last_a = 0;
    (void)h;
    if (fd == BAD_SOCK) return -1;
    if (!server) {
        sock_reuse(fd);
        if (sock_bind(fd, 5353) == 0 && sock_join(fd) == 0) {
            joined = BC_TRUE;
            qu = BC_FALSE;
        } else {
            sock_close(fd);
            fd = sock_udp();
            if (fd == BAD_SOCK) return -1;
            sock_bind(fd, 0);
        }
    } else {
        sock_bind(fd, 0);
    }
    browse_query(fd, dst, dport, qu, svc, ptr, 3);
    for (;;) {
        long now = now_ms(), left = window_ms - (now - start), n;
        const char *hosts[8];
        int nh, i;
        uint16_t at[8];
        if (left <= 0) break;
        if (!sent_again && now - start > window_ms / 3) {   /* a second chance for slow responders */
            browse_query(fd, dst, dport, qu, svc, ptr, 3);
            sent_again = 1;
        }
        n = sock_recv(fd, buf, sizeof buf, left > 100 ? 100 : left);
        if (n > 0 && bc_mdns_is_response(buf, (size_t)n))
            bc_mdns_catalog_add_message(cat, buf, (size_t)n);
        nh = bc_mdns_unresolved(cat, hosts, 8);
        if (nh && now - last_a > 300) {              /* SRV target without an A record */
            for (i = 0; i < nh; i++) at[i] = BC_MDNS_A;
            browse_query(fd, dst, dport, qu, hosts, at, nh);
            last_a = now;
        }
    }
    sock_close(fd);
    if (how && howcap) {
        const char *m = server ? "direct query" : joined ? "multicast" : "one-shot query (no multicast join)";
        size_t k = 0;
        while (m[k] && k + 1 < howcap) { how[k] = m[k]; k++; }
        how[k] = 0;
    }
    return bc_mdns_receivers(cat, rs, 8) >= 0 ? bc_mdns_receivers(cat, rs, 8) : 0;
}
