/*
 * telemetry_main.c - command-line example / smoke test for device_telemetry.
 *
 * Build (native or cross):
 *   gcc -std=gnu99 -Wall -Wextra -O2 -o telemetry telemetry_main.c device_telemetry.c
 *   arm-linux-gnueabihf-gcc -std=gnu99 -Wall -Wextra -O2 -o telemetry \
 *       telemetry_main.c device_telemetry.c
 *
 * Usage:
 *   ./telemetry                        # dump one snapshot to stdout
 *   ./telemetry <dir> <keep>           # write snapshot file, keep newest N
 *   ./telemetry <dir> <keep> <ifname> <pid>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "device_telemetry.h"

static void usage(const char *prog)
{
	fprintf(stderr,
	        "Usage: %s [dir keep [ifname [pid]]]\n"
	        "  dir    : snapshot directory (e.g. /mnt/card/netdiag)\n"
	        "  keep   : number of snapshots to retain\n"
	        "  ifname : network interface (default eth0)\n"
	        "  pid    : application pid to inspect (default self)\n"
	        "No args : dump one snapshot to stdout.\n",
	        prog);
}

int main(int argc, char *argv[])
{
	const char *dir = NULL;
	int keep = 20;
	const char *ifname = "eth0";
	pid_t pid = getpid();
	int rc;

	if (argc == 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
		usage(argv[0]);
		return 0;
	}

	if (argc >= 3) {
		dir = argv[1];
		keep = atoi(argv[2]);
		if (argc >= 4) ifname = argv[3];
		if (argc >= 5) pid = (pid_t)atoi(argv[4]);

		rc = telemetry_snapshot(dir, keep, pid, ifname, NULL);
		printf("snapshot -> %s (keep=%d) rc=%d\n", dir, keep, rc);
		return (rc == 0) ? 0 : 1;
	}

	rc = telemetry_collect(stdout, pid, ifname, NULL);
	return (rc == 0) ? 0 : 1;
}
