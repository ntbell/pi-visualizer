#include "web/access.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static int v4_local(const unsigned char *a)
{
    return a[0] == 127 ||                                  /* loopback */
           a[0] == 10 ||                                   /* 10/8 */
           (a[0] == 172 && (a[1] & 0xf0) == 16) ||         /* 172.16/12 */
           (a[0] == 192 && a[1] == 168) ||                 /* 192.168/16 */
           (a[0] == 169 && a[1] == 254);                   /* link-local */
}

int access_addr_local(const char *ip)
{
    if (!ip || !*ip) return 0;
    unsigned char a[16];
    if (inet_pton(AF_INET, ip, a) == 1)
        return v4_local(a);
    if (inet_pton(AF_INET6, ip, a) == 1) {
        static const unsigned char loop[16] = { [15] = 1 };
        if (memcmp(a, loop, 16) == 0) return 1;                    /* ::1 */
        if (a[0] == 0xfe && (a[1] & 0xc0) == 0x80) return 1;      /* fe80::/10 link-local */
        if ((a[0] & 0xfe) == 0xfc) return 1;                       /* fc00::/7 unique-local */
        static const unsigned char mapped[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };
        if (memcmp(a, mapped, 12) == 0) return v4_local(a + 12);   /* ::ffff:a.b.c.d */
    }
    return 0;
}

/* Copy the host part of a Host header (strip :port, keep [v6]). */
static int host_part(const char *host, char *out, size_t n)
{
    if (!host || !*host || strlen(host) >= n) return -1;
    if (host[0] == '[') {
        const char *end = strchr(host, ']');
        if (!end) return -1;
        size_t len = (size_t)(end - host - 1);
        memcpy(out, host + 1, len);
        out[len] = 0;
        if (end[1] && end[1] != ':') return -1;
        return 1;   /* IPv6 literal */
    }
    const char *colon = strchr(host, ':');
    size_t len = colon ? (size_t)(colon - host) : strlen(host);
    memcpy(out, host, len);
    out[len] = 0;
    if (colon) {
        for (const char *p = colon + 1; *p; p++)
            if (!isdigit((unsigned char)*p)) return -1;
    }
    return 0;
}

int access_host_ok(const char *host, const char *hostname)
{
    char h[256];
    int kind = host_part(host, h, sizeof h);
    if (kind < 0) return 0;
    unsigned char a[16];
    if (kind == 1) return inet_pton(AF_INET6, h, a) == 1;
    if (inet_pton(AF_INET, h, a) == 1) return 1;
    if (strcasecmp(h, "localhost") == 0) return 1;
    char mdns[300];
    snprintf(mdns, sizeof mdns, "%s.local", hostname && *hostname ? hostname : "vis");
    if (strcasecmp(h, mdns) == 0) return 1;
    return strcasecmp(h, "vis.local") == 0;
}

int access_origin_ok(const char *origin, const char *host)
{
    if (!origin || !host) return 0;
    if (strncasecmp(origin, "http://", 7) != 0) return 0;
    return strcasecmp(origin + 7, host) == 0;
}
