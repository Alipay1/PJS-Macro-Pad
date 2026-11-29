/* One active page plus the last 64 committed page changes. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MP_PAGE_HISTORY_LIMIT 64

typedef struct {
    uint16_t pages[MP_PAGE_HISTORY_LIMIT + 1];
    uint8_t first;        /* ring slot of the oldest retained visit */
    uint8_t cursor, last; /* offsets from first */
} mp_page_history_t;

static inline void mp_history_reset(mp_page_history_t *h, uint16_t page)
{
    h->first = h->cursor = h->last = 0;
    h->pages[0] = page;
}

static inline uint8_t mp_history_slot(const mp_page_history_t *h, uint8_t offset)
{
    return (h->first + offset) % (MP_PAGE_HISTORY_LIMIT + 1);
}

static inline uint16_t mp_history_current(const mp_page_history_t *h)
{
    return h->pages[mp_history_slot(h, h->cursor)];
}

static inline bool mp_history_visit(mp_page_history_t *h, uint16_t page)
{
    if (page == mp_history_current(h)) return false;
    if (h->cursor == MP_PAGE_HISTORY_LIMIT) h->first = mp_history_slot(h, 1);
    else ++h->cursor;
    h->last = h->cursor; /* A new visit replaces the forward branch. */
    h->pages[mp_history_slot(h, h->cursor)] = page;
    return true;
}

static inline bool mp_history_can_back(const mp_page_history_t *h) { return h->cursor > 0; }
static inline bool mp_history_can_forward(const mp_page_history_t *h) { return h->cursor < h->last; }

static inline bool mp_history_back(mp_page_history_t *h)
{
    if (!mp_history_can_back(h)) return false;
    --h->cursor;
    return true;
}

static inline bool mp_history_forward(mp_page_history_t *h)
{
    if (!mp_history_can_forward(h)) return false;
    ++h->cursor;
    return true;
}
