/* Caller serializes access. Preserve press/lift boundaries, merge moves within
 * one contact; if a stalled consumer misses edges, cancel instead of tapping. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct { int x, y; bool down, failed; } mp_contact_t;
typedef struct { mp_contact_t ring[8], current; unsigned head, count; bool wait_lift; } mp_contacts_t;
static inline void mp_contacts_push(mp_contacts_t *q, mp_contact_t v)
{
    if (q->wait_lift) {
        if (v.down || v.failed) return;
        q->wait_lift = false;
    }
    if (q->count) {
        unsigned last = (q->head + q->count - 1) % 8;
        if (q->ring[last].down == v.down && q->ring[last].failed == v.failed) { q->ring[last] = v; return; }
    }
    if (q->count == 8) {
        q->head = q->count = 0;
        q->wait_lift = v.down || v.failed;
        q->ring[q->count++] = (mp_contact_t){.failed=true};
        if (q->wait_lift) return;
    }
    q->ring[(q->head + q->count++) % 8] = v;
}
static inline mp_contact_t mp_contacts_next(mp_contacts_t *q)
{
    if (q->count) { q->current = q->ring[q->head]; q->head=(q->head+1)%8; --q->count; }
    return q->current;
}
