#include "test.h"
#include "web/access.h"

static void test_addresses(void)
{
    const char *local[] = { "127.0.0.1", "10.1.2.3", "172.16.0.1", "172.31.255.255", "192.168.1.20",
                            "169.254.10.10", "::1", "fe80::1", "fd12:3456::1", "::ffff:192.168.0.5" };
    const char *remote[] = { "8.8.8.8", "172.32.0.1", "172.15.255.255", "100.64.0.1", "192.169.0.1",
                             "2001:4860:4860::8888", "::ffff:8.8.8.8", "", "not-an-ip", "1.2.3" };
    for (size_t i = 0; i < sizeof local / sizeof *local; i++)
        CHECK(access_addr_local(local[i]), "%s should be local", local[i]);
    for (size_t i = 0; i < sizeof remote / sizeof *remote; i++)
        CHECK(!access_addr_local(remote[i]), "%s should be rejected", remote[i]);
}

static void test_hosts(void)
{
    const char *ok[] = { "vis.local", "VIS.LOCAL", "vis.local:80", "localhost:8080", "192.168.1.20",
                         "192.168.1.20:80", "[fe80::1]", "[fe80::1]:80" };
    const char *bad[] = { "evil.example.com", "vis.local.evil.com", "vis.local:80x", "", "[fe80::1",
                          "attacker.com:80", "other.local" };
    for (size_t i = 0; i < sizeof ok / sizeof *ok; i++)
        CHECK(access_host_ok(ok[i], "vis"), "host %s should be allowed", ok[i]);
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        CHECK(!access_host_ok(bad[i], "vis"), "host %s should be rejected", bad[i]);
    CHECK(access_host_ok("frame.local", "frame"), "custom hostname");
}

static void test_origin(void)
{
    CHECK(access_origin_ok("http://vis.local", "vis.local"), "same origin");
    CHECK(access_origin_ok("http://192.168.1.5:8080", "192.168.1.5:8080"), "same origin with port");
    CHECK(!access_origin_ok("http://evil.com", "vis.local"), "cross origin");
    CHECK(!access_origin_ok("https://vis.local", "vis.local"), "scheme mismatch");
    CHECK(!access_origin_ok(NULL, "vis.local"), "missing origin");
    CHECK(!access_origin_ok("null", "vis.local"), "opaque origin");
    CHECK(!access_origin_ok("http://vis.local.evil.com", "vis.local"), "prefix trick");
}

int main(void)
{
    RUN(test_addresses);
    RUN(test_hosts);
    RUN(test_origin);
    return TEST_SUMMARY();
}
