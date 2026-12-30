#undef NDEBUG
#include "ds4_policy.h"
#include <assert.h>

int main(void)
{
    struct connections list = {.powered=true, .count=2, .peers={
        {.address="01:02:03:04:05:06", .ds4_candidate=true},
        {.address="02:02:03:04:05:06", .ds4_candidate=true}
    }};
    struct peer *a = &list.peers[0], *b = &list.peers[1];
    assert(!ds4_select(&list, ""));
    assert(ds4_select(&list, b->address) == b);
    b->blocked = true;
    assert(!ds4_select(&list, b->address));
    assert(ds4_select(&list, "") == a);
    list.powered = false;
    assert(!ds4_select(&list, ""));
    list.powered = true;
    a->saved = true;
    assert(!ds4_select(&list, ""));

    struct ds4_retry state = {0};
    a->trusted = a->auto_connect = true;
    assert(!ds4_due(&state, a, 1)); /* other peripherals */
    a->ds4 = true;
    assert(ds4_due(&state, a, 1));
    assert(!ds4_due(&state, a, 5));
    assert(ds4_due(&state, a, 6));
    assert(!ds4_due(&state, a, 20));
    assert(ds4_due(&state, a, 21));
    assert(!ds4_due(&state, a, 50));
    assert(ds4_due(&state, a, 51));
    a->connected = true;
    assert(!ds4_due(&state, a, 52));
    a->connected = false;
    assert(ds4_due(&state, a, 53));
    a->auto_paused = true;
    assert(!ds4_due(&state, a, 200));
    a->auto_paused = false;
    a->trusted = false;
    assert(!ds4_due(&state, a, 300));
    return 0;
}
