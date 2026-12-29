/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
/* A silent screen is normal. Recovery needs a controller restart, sleep
 * indication, or repeated failures while the interrupt remains asserted. */
typedef struct {
    unsigned int failures, pending, cooldown, attempts;
} OP13_RECOVERY;
enum { OP13_QUIET, OP13_REPORT, OP13_BAD_READ, OP13_RESTART };
static int op13_recovery_step(OP13_RECOVERY *r,unsigned int event,int irq_low) {
    if(r->cooldown)r->cooldown--;
    if(event==OP13_REPORT){
        r->failures=r->pending=0;
    }else if(event==OP13_RESTART){
        r->pending=1;
    }else if(event==OP13_BAD_READ&&irq_low){
        if(r->failures<128)++r->failures;
        if(r->failures==128)r->pending=1;
    }else r->failures=0;
    if(!r->pending||r->cooldown||r->attempts>=3)return 0;
    ++r->attempts;
    r->cooldown=2500; /* At least 10 seconds with the existing 4 ms poll. */
    r->pending=0;r->failures=0;
    return 1;
}
