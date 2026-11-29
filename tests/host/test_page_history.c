#include <assert.h>
#include <stdio.h>
#include "mp_page_history.h"

int main(void)
{
    mp_page_history_t h;
    mp_history_reset(&h, 299);
    assert(mp_history_current(&h) == 299 && !mp_history_back(&h) && !mp_history_forward(&h));
    assert(!mp_history_visit(&h, 299));

    /* A -> B -> A is two visits; selecting the current page while backed up preserves B. */
    assert(mp_history_visit(&h, 12) && mp_history_visit(&h, 299));
    assert(mp_history_back(&h) && mp_history_current(&h) == 12);
    assert(mp_history_back(&h) && mp_history_current(&h) == 299);
    assert(!mp_history_visit(&h, 299) && mp_history_forward(&h) && mp_history_current(&h) == 12);
    assert(mp_history_visit(&h, 3) && !mp_history_can_forward(&h));
    assert(mp_history_back(&h) && mp_history_current(&h) == 12);
    assert(mp_history_forward(&h) && mp_history_current(&h) == 3);

    /* Wrap more than twice. Retain 64 actual jumps, in both directions. */
    mp_history_reset(&h, 400);
    for (uint16_t page = 401; page <= 600; ++page) assert(mp_history_visit(&h, page));
    for (unsigned step = 1; step <= 64; ++step)
        assert(mp_history_back(&h) && mp_history_current(&h) == 600-step);
    assert(!mp_history_back(&h));
    for (unsigned step = 1; step <= 64; ++step)
        assert(mp_history_forward(&h) && mp_history_current(&h) == 536+step);
    assert(!mp_history_forward(&h));

    /* Fork a full, wrapped timeline. Its oldest unexpired visit is still reachable. */
    assert(mp_history_back(&h) && mp_history_back(&h) && mp_history_visit(&h, 42));
    assert(!mp_history_forward(&h));
    for (unsigned step = 0; step < 63; ++step)
        assert(mp_history_back(&h) && mp_history_current(&h) == 598-step);
    assert(!mp_history_back(&h));
    mp_history_reset(&h, 7);
    assert(mp_history_current(&h) == 7 && !mp_history_can_back(&h) && !mp_history_can_forward(&h));
    puts("page history passed");
    return 0;
}
