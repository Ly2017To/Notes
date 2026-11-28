/*
 * device_telemetry.h - maintenance telemetry collection for Linux embedded devices.
 *
 * Collects the runtime information an on-site engineer needs to diagnose
 * common field issues (network outage, memory/fd leak, process hang,
 * storage exhaustion, driver errors). Only /proc, /sys and standard tools
 * are used; no third-party dependencies.
 */
#ifndef DEVICE_TELEMETRY_H
#define DEVICE_TELEMETRY_H

#include <stdio.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Optional callback for device-specific diagnostics (FPGA registers,
 * sensors, temperature, ...). It receives an open stream and should write
 * plain text to it. Return 0 on success, non-zero on failure.
 */
typedef int (*telemetry_extra_fn)(FILE *out);

/*
 * Individual collectors. Each returns 0 on success, non-zero on failure.
 * They never terminate the process; partial output is still produced.
 */
int telemetry_system(FILE *out);                  /* kernel, hostname, uptime, load, cpu, mem, swap, time */
int telemetry_process(FILE *out, pid_t pid);      /* state, threads, memory, cmdline, fd count/targets */
int telemetry_network(FILE *out, const char *ifname); /* ifaces, carrier, counters, ip/route/arp/dns, sockets, tcp */
int telemetry_storage(FILE *out);                 /* mounts + usage */
int telemetry_dmesg(FILE *out, int tail_lines);   /* tail of kernel log (<=0 = all) */
int telemetry_kernel(FILE *out);                  /* cmdline already in system; modules + interrupts */
int telemetry_thermal(FILE *out);                 /* thermal zones (temperature) */

/*
 * Collect a full snapshot into an already-open stream.
 * pid:        application pid to inspect (typically getpid()).
 * ifname:     network interface (typically "eth0"); NULL => "eth0".
 * extra:      optional device-specific callback, may be NULL.
 * Returns 0 on success, non-zero if any collector failed.
 */
int telemetry_collect(FILE *out, pid_t pid, const char *ifname, telemetry_extra_fn extra);

/*
 * Collect a snapshot and write it to a file under `dir`, keeping only the
 * newest `keep` files. Returns 0 on success, non-zero on failure.
 */
int telemetry_snapshot(const char *dir, int keep, pid_t pid,
                       const char *ifname, telemetry_extra_fn extra);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_TELEMETRY_H */
