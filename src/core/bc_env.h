/* bc_env.h - the other seams: clock, randomness, log, store, memory.
 * Grouped in one struct so the core gets its whole environment in one
 * pointer: the whole outside world, one register away. Tests fill it with
 * fixed clocks and seeded randomness, so every run replays frame-exact.
 */
#ifndef BC_ENV_H
#define BC_ENV_H

#include "bc_types.h"

/* Log levels, loudest first. */
typedef enum bc_log_level {
    BC_LOG_ERROR, BC_LOG_WARN, BC_LOG_INFO, BC_LOG_DEBUG
} bc_log_level;

typedef struct bc_env {
    void *ctx;
    /* Monotonic microseconds (E-clock on the Amiga). */
    uint64_t (*now_us)(void *ctx);
    /* Wall clock as 64-bit NTP time (seconds since 1900 << 32 | fraction). */
    uint64_t (*ntp_now)(void *ctx);
    /* Fill with unpredictable bytes. */
    void (*random)(void *ctx, uint8_t *out, size_t len);
    /* One log line, without a newline. */
    void (*log)(void *ctx, bc_log_level level, const char *text);
    /* Named blobs (credentials, settings). get returns the length read,
     * or -1 if absent; put returns 0 on success. */
    long (*store_get)(void *ctx, const char *name, uint8_t *buf, size_t cap);
    int (*store_put)(void *ctx, const char *name, const uint8_t *data, size_t len);
    /* Setup-time memory only; never called from the realtime path. */
    void *(*alloc)(void *ctx, size_t len);
    void (*free)(void *ctx, void *p);
} bc_env;

#endif
