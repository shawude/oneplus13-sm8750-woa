#ifndef OP13_TOUCH_SHARED_H
#define OP13_TOUCH_SHARED_H

#include <stdint.h>

#define OP13_TOUCH_MAGIC    0x3331504Fu /* 'OP13' */
#define OP13_MAX_CONTACTS   10u

typedef struct _OP13_CONTACT {
    uint16_t x;       /* 0..1439 (portrait sensor X) */
    uint16_t y;       /* 0..3167 (portrait sensor Y) */
    uint8_t  slot;    /* 0..9 */
    uint8_t  active;  /* 0 or 1 */
    uint16_t pad;
} OP13_CONTACT;

typedef struct _OP13_TOUCH_STATE {
    uint32_t magic;
    uint32_t seq;
    uint32_t ready;
    uint32_t count;
    OP13_CONTACT contacts[OP13_MAX_CONTACTS];
} OP13_TOUCH_STATE;

#endif
