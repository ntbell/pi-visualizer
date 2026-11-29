#include "audio/ring.h"
#include "test.h"

static void test_wraparound(void)
{
    vis_ring r;
    CHECK(ring_init(&r, 8) == 0, "init");
    float in[5], out[8];
    float next_in = 0, next_out = 0;
    int ok = 1;
    for (int round = 0; round < 20; round++) {
        for (int i = 0; i < 5; i++) in[i] = next_in++;
        CHECK(ring_write(&r, in, 5) == 5, "write round %d", round);
        CHECK(ring_available(&r) == 5, "available");
        size_t got = ring_read(&r, out, 5);
        CHECK(got == 5, "read");
        for (size_t i = 0; i < got; i++)
            if (out[i] != next_out++) ok = 0;
    }
    CHECK(ok, "samples came out in order across wraparound");
    ring_free(&r);
}

static void test_full_drops(void)
{
    vis_ring r;
    ring_init(&r, 8);
    float in[12] = {0};
    CHECK(ring_write(&r, in, 12) == 8, "only capacity is written");
    CHECK(atomic_load(&r.dropped) == 4, "drop count recorded");
    CHECK(ring_init(&r, 6) != 0, "non power of two rejected");
    ring_free(&r);
}

int main(void)
{
    RUN(test_wraparound);
    RUN(test_full_drops);
    return TEST_SUMMARY();
}
