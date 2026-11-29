/* LAN-only access rules for the dashboard (PLAN.md §8.1). Pure functions so
 * they are unit-tested; web.c applies them to every request. */
#ifndef VIS_ACCESS_H
#define VIS_ACCESS_H

/* Source address is loopback, private (RFC 1918), link-local, CGNAT-free
 * IPv4 or IPv6 loopback / link-local / unique-local. Global addresses fail. */
int access_addr_local(const char *ip);

/* Host header names this device: <hostname>.local, localhost, or an IP
 * literal (with optional port). Blocks DNS-rebinding hostnames. */
int access_host_ok(const char *host, const char *hostname);

/* For state-changing requests: Origin must be http://<same host>. */
int access_origin_ok(const char *origin, const char *host);

#endif
