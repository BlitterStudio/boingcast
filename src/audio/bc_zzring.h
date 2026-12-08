/* bc_zzring.h - the producer side of a ZZ9000 audio-fabric direct ring.
 *
 * The ZZ9000's firmware leases a PCM ring on the card to a client: the
 * client writes stereo 16-bit frames straight into the board's memory and
 * publishes a write cursor in a control line; the card plays whole 20 ms
 * periods, converts them to its 48 kHz output and hands back credit through
 * a consumed cursor in its own control line. Both lines are guarded by an
 * even/odd sequence counter. Layout and protocol as documented by the
 * ZZ9000 SDK (BlitterStudio/zz9000-firmware, sdk/include/zz9k/abi.h and
 * audio.h, MIT; see licenses/THIRD-PARTY-NOTICES.txt). Portable C with no
 * hardware attached: src/cx/bc_mirror.c maps it onto the board, the PC
 * tests (tests/test_zzring.c) run it against a simulated card.
 */
#ifndef BC_ZZRING_H
#define BC_ZZRING_H

#include "../core/bc_types.h"

/* mailbox opcodes and the inline payload size */
#define BC_ZZ_OP_RING_ACQUIRE   0x0513
#define BC_ZZ_OP_RING_RELEASE   0x0514
#define BC_ZZ_PAYLOAD           48

/* acquire flags: the source rate is given; bit 1 asks for big-endian
 * samples (firmware since v2.8.2, not in the public SDK: the request falls
 * back to little-endian with a swap when the card says BAD_REQUEST) */
#define BC_ZZ_ACQ_SOURCE_RATE   0x1UL
#define BC_ZZ_ACQ_S16BE         0x2UL
/* sample contracts in a grant */
#define BC_ZZ_CONTRACT_RATE_LE  2UL
#define BC_ZZ_CONTRACT_RATE_BE  4UL
/* grant result flags */
#define BC_ZZ_RES_GAIN_BOUNDED  0x1UL
#define BC_ZZ_RES_ZORRO2        0x2UL
/* firmware line status */
#define BC_ZZ_ST_OK             0UL
#define BC_ZZ_ST_HEARTBEAT      1UL
#define BC_ZZ_ST_CURSOR         2UL
/* the card's period, output side, and the meter identity we play as */
#define BC_ZZ_PERIOD_BYTES      3840UL
#define BC_ZZ_PERIOD_US         20000UL
#define BC_ZZ_IDENTITY          3UL     /* ZZ9K_AUDIO_METER_IDENTITY_SDK_STREAM */
#define BC_ZZ_CONTROL_SIZE      128UL

/* What the card granted, from the acquire result. */
typedef struct bc_zzgrant {
    uint32_t slot, generation;
    uint32_t ring_offset, ring_capacity;    /* bytes, board offsets */
    uint32_t control_offset;
    uint32_t contract, slot_count, flags, rate;
} bc_zzgrant;

/* The acquire payload: slot (1 or 2), 44100 Hz, gain 128 (unity), big- or
 * little-endian samples. */
void bc_zzring_acquire_payload(uint8_t p[BC_ZZ_PAYLOAD], uint32_t slot, uint32_t rate, bc_bool be);
/* The release payload for a grant. */
void bc_zzring_release_payload(uint8_t p[BC_ZZ_PAYLOAD], const bc_zzgrant *g);
/* Parse and check a grant: the slot, the contract that was asked for, the
 * rate, the geometry, and that ring and control block lie inside the board
 * and apart. 0 when it can be used; otherwise which check refused it, and
 * it must be released. */
#define BC_ZZ_GRANT_SLOT     (-1)
#define BC_ZZ_GRANT_CONTRACT (-2)
#define BC_ZZ_GRANT_GEOMETRY (-3)
#define BC_ZZ_GRANT_RANGE    (-4)
int bc_zzring_grant(bc_zzgrant *g, const uint8_t p[BC_ZZ_PAYLOAD], uint32_t board_size,
                    uint32_t rate, bc_bool be);

/* Getting a lease. call sends one mailbox request (opcode, 48 payload
 * bytes) and returns the card's status with the reply payload in result;
 * BC_ZZ_S_BADREPLY when the reply was not the one asked for (result then
 * holds what came, zero-filled). */
#define BC_ZZ_S_OK          0
#define BC_ZZ_S_BUSY        2
#define BC_ZZ_S_UNSUPPORTED 3
#define BC_ZZ_S_BAD_REQUEST 4
#define BC_ZZ_S_TIMEOUT     7
#define BC_ZZ_S_BADREPLY    (-1)
typedef int (*bc_zzcall)(void *ctx, unsigned op, const uint8_t payload[BC_ZZ_PAYLOAD],
                         uint8_t result[BC_ZZ_PAYLOAD]);

#define BC_ZZ_LEASE_OK      0
#define BC_ZZ_LEASE_BUSY    1       /* taken for now: ask again in a second */
#define BC_ZZ_LEASE_NONE    (-1)    /* this card will not: *why says it */
/* Ask for a ring: big-endian samples first, then little-endian (older
 * firmware), slot 1 then slot 2 each time. A grant that fails
 * bc_zzring_grant is handed back at once. At most one lease is held when
 * this returns, and only with BC_ZZ_LEASE_OK. */
int bc_zzring_lease(bc_zzgrant *g, bc_zzcall call, void *ctx, uint32_t board_size, uint32_t rate,
                    const char **why);
void bc_zzring_release(const bc_zzgrant *g, bc_zzcall call, void *ctx);

/* The producer. ring and ctl point at the board (base + offsets). sync,
 * when set, keeps the CPU cache honest: to_card 1 after writing a range,
 * 0 before reading one. */
typedef struct bc_zzring {
    volatile uint8_t *ring, *ctl;
    uint32_t cap, generation;
    uint32_t period;                /* bytes the card takes per 20 ms (rate / 50 frames) */
    uint64_t wr;                    /* bytes written since the grant */
    uint32_t at;                    /* wr modulo the capacity (no 64-bit division) */
    uint64_t credit;                /* the card's consumed cursor, last seen */
    uint32_t seq, heartbeat;
    bc_bool swap;                   /* little-endian contract: swap each sample */
    bc_bool seen;                   /* the card has written its line */
    uint32_t stall, stall_max;      /* polls without progress, and the limit */
    void (*sync)(void *ctx, volatile void *p, uint32_t n, int to_card);
    void *sync_ctx;
} bc_zzring;

void bc_zzring_init(bc_zzring *r, volatile uint8_t *board, const bc_zzgrant *g,
                    void (*sync)(void *, volatile void *, uint32_t, int), void *sync_ctx);
/* Read the card's line: 0 with *queued = bytes the card still holds, -1 when
 * the lease is gone (revoked, cursor fault, other generation, a line that
 * went back to zero: the slot was leased anew), 1 when the line was being
 * written (try again on the next pass). A card that stops moving counts as
 * gone too: stall_max polls (200 after init: 2 s at 10 ms) in which the
 * line could not be read, was never written, or gave no credit although a
 * whole period was waiting. */
int bc_zzring_poll(bc_zzring *r, uint32_t *queued);
/* Room for whole frames, from the last poll. */
uint32_t bc_zzring_room(const bc_zzring *r);
/* n frames (L16 | R16 in one long each) into the ring, wrapping at its end,
 * one long store each. n must fit bc_zzring_room. */
void bc_zzring_write(bc_zzring *r, const uint32_t *frames, uint32_t n);
/* The producer line: write cursor and a fresh heartbeat. Call at least
 * every few hundred ms, also when nothing was written (the card revokes a
 * lease whose heartbeat stands still for 2 s). */
void bc_zzring_publish(bc_zzring *r);

/* big-endian 32-bit access in one long store or load, either host order */
void bc_zz_st32(volatile uint8_t *p, uint32_t v);
uint32_t bc_zz_ld32(const volatile uint8_t *p);

#endif
