/* bc_tlv8.h - HomeKit TLV8, the lingua franca of pairing: tag, length
 * (<= 255), value; longer values are split into consecutive records with
 * the same tag. Three bytes of framing overhead never hurt anyone. */
#ifndef BC_TLV8_H
#define BC_TLV8_H

#include "bc_types.h"

/* HAP pairing tags used by AirPlay (the values are on the wire, hands off). */
enum {
    BC_TLV_METHOD = 0x00, BC_TLV_IDENTIFIER = 0x01, BC_TLV_SALT = 0x02,
    BC_TLV_PUBLICKEY = 0x03, BC_TLV_PROOF = 0x04, BC_TLV_ENCRYPTED = 0x05,
    BC_TLV_STATE = 0x06, BC_TLV_ERROR = 0x07, BC_TLV_SIGNATURE = 0x0A,
    BC_TLV_FLAGS = 0x13
};

/* Writer state: out/cap is the buffer, len the fill level, overflow sticky. */
typedef struct bc_tlvw {
    uint8_t *out;
    size_t cap, len;
    bc_bool overflow;
} bc_tlvw;

void bc_tlv_init(bc_tlvw *w, uint8_t *out, size_t cap);
/* Append one item (an empty value still writes one record). */
void bc_tlv_put(bc_tlvw *w, uint8_t tag, const uint8_t *v, size_t len);
void bc_tlv_put_byte(bc_tlvw *w, uint8_t tag, uint8_t v);

/* Find tag and join its consecutive fragments into out. Returns the value
 * length, or -1 if absent or longer than cap. */
long bc_tlv_get(const uint8_t *tlv, size_t len, uint8_t tag, uint8_t *out, size_t cap);

#endif
