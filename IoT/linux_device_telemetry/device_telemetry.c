/*
 * device_telemetry.c - maintenance telemetry collection for Linux embedded devices.
 *
 * Only /proc, /sys and standard tools (ip, dmesg) are used. Every collector
 * is best-effort: it returns non-zero on failure but never terminates the
 * process, and partial output is still written.
 */
/* Feature-test macro must be defined before any system header to expose
 * POSIX.1-2008 interfaces (localtime_r, readlink, statvfs, popen, ...)
 * consistently across glibc / musl / uClibc. */
#if !defined(_POSIX_C_SOURCE) || _POSIX_C_SOURCE < 200809L
#undef  _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>

#include "device_telemetry.h"

typedef struct {
	char path[512];
	time_t mt;
} telemetry_file_t;

/* ---- internal helpers ---------------------------------------------------- */

static int telemetry_read_value(const char *path, char *buf, size_t len)
{
	FILE *f = fopen(path, "r");
	size_t n;
	if (!f) return -1;
	if (!fgets(buf, (int)len, f)) { fclose(f); return -1; }
	n = strlen(buf);
	while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
	fclose(f);
	return 0;
}

static int telemetry_dump_file(FILE *out, const char *path)
{
	FILE *f = fopen(path, "r");
	char line[512];
	if (!f) return -1;
	while (fgets(line, sizeof(line), f)) fputs(line, out);
	fclose(f);
	return 0;
}

/* Run a shell command and forward its stdout to `out`. */
static int telemetry_run(FILE *out, const char *cmd)
{
	FILE *p = popen(cmd, "r");
	char line[512];
	if (!p) return -1;
	while (fgets(line, sizeof(line), p)) fputs(line, out);
	return (pclose(p) == 0) ? 0 : -1;
}

/* Extract the value part of a "key : value" line. */
static void telemetry_kv_value(const char *line, char *val, size_t len)
{
	const char *p = strchr(line, ':');
	size_t n;
	if (!p) { val[0] = 0; return; }
	p++;
	while (*p == ' ' || *p == '\t') p++;
	n = strlen(p);
	while (n > 0 && (p[n - 1] == '\n' || p[n - 1] == '\r')) n--;
	if (n >= len) n = len - 1;
	memcpy(val, p, n);
	val[n] = 0;
}

static int telemetry_hex2int(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return 0;
}

static const char *tcp_state_name(const char *st)
{
	if (!strcmp(st, "01")) return "ESTABLISHED";
	if (!strcmp(st, "02")) return "SYN_SENT";
	if (!strcmp(st, "03")) return "SYN_RECV";
	if (!strcmp(st, "04")) return "FIN_WAIT1";
	if (!strcmp(st, "05")) return "FIN_WAIT2";
	if (!strcmp(st, "06")) return "TIME_WAIT";
	if (!strcmp(st, "07")) return "CLOSE";
	if (!strcmp(st, "08")) return "CLOSE_WAIT";
	if (!strcmp(st, "09")) return "LAST_ACK";
	if (!strcmp(st, "0A")) return "LISTEN";
	return "UNKNOWN";
}

static int telemetry_is_virtual_fs(const char *type)
{
	static const char *v[] = {
		"proc", "sysfs", "tmpfs", "devtmpfs", "devpts", "cgroup", "cgroup2",
		"debugfs", "securityfs", "mqueue", "configfs", "hugetlbfs", "pstore",
		"bpf", "ramfs", "tracefs", "fusectl", NULL
	};
	int i;
	for (i = 0; v[i] != NULL; i++)
		if (strcmp(type, v[i]) == 0) return 1;
	return 0;
}

/* ---- collectors ---------------------------------------------------------- */

int telemetry_system(FILE *out)
{
	struct utsname uts;
	char host[256] = {0};
	char buf[256];
	time_t t = time(NULL);
	struct tm tmv;
	FILE *f;
	char line[256];
	int cpu_count = 0;

	fprintf(out, "\n===== [1] SYSTEM =====\n");

	if (uname(&uts) == 0)
		fprintf(out, "kernel      : %s %s %s (%s)\n",
		        uts.sysname, uts.release, uts.version, uts.machine);
	if (gethostname(host, sizeof(host)) == 0)
		fprintf(out, "hostname    : %s\n", host);

	localtime_r(&t, &tmv);
	strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmv);
	fprintf(out, "time        : %s\n", buf);

	if (telemetry_read_value("/proc/uptime", buf, sizeof(buf)) == 0)
		fprintf(out, "uptime      : %s (seconds, idle)\n", buf);
	if (telemetry_read_value("/proc/loadavg", buf, sizeof(buf)) == 0)
		fprintf(out, "loadavg     : %s\n", buf);
	if (telemetry_read_value("/proc/cmdline", buf, sizeof(buf)) == 0)
		fprintf(out, "cmdline     : %s\n", buf);

	/* CPU model + core count */
	f = fopen("/proc/cpuinfo", "r");
	if (f) {
		char model[256] = {0}, hw[256] = {0};
		while (fgets(line, sizeof(line), f)) {
			if (strncmp(line, "processor", 9) == 0) cpu_count++;
			else if (strncmp(line, "model name", 10) == 0 && model[0] == 0)
				telemetry_kv_value(line, model, sizeof(model));
			else if (strncmp(line, "Hardware", 8) == 0 && hw[0] == 0)
				telemetry_kv_value(line, hw, sizeof(hw));
		}
		fclose(f);
		fprintf(out, "cpu         : %d core(s), %s\n",
		        cpu_count, model[0] ? model : (hw[0] ? hw : "unknown"));
	}

	/* memory + swap */
	f = fopen("/proc/meminfo", "r");
	if (f) {
		while (fgets(line, sizeof(line), f)) {
			size_t n;
			if (strncmp(line, "MemTotal:", 9) != 0 &&
			    strncmp(line, "MemFree:", 8) != 0 &&
			    strncmp(line, "MemAvailable:", 13) != 0 &&
			    strncmp(line, "SwapTotal:", 10) != 0 &&
			    strncmp(line, "SwapFree:", 9) != 0)
				continue;
			n = strlen(line);
			while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
			fprintf(out, "mem         : %s\n", line);
		}
		fclose(f);
	}
	return 0;
}

int telemetry_process(FILE *out, pid_t pid)
{
	char path[256];
	char line[256];
	FILE *f;
	DIR *d;
	struct dirent *e;
	int count = 0;
	size_t i, got;

	if (pid <= 0) pid = getpid();

	fprintf(out, "\n===== [2] PROCESS (pid=%d) =====\n", (int)pid);

	snprintf(path, sizeof(path), "/proc/%d/status", (int)pid);
	f = fopen(path, "r");
	if (!f) {
		fprintf(out, "process     : not found (%s)\n", path);
		return -1;
	}
	while (fgets(line, sizeof(line), f)) {
		size_t n;
		if (strncmp(line, "Name:", 5) != 0 &&
		    strncmp(line, "State:", 6) != 0 &&
		    strncmp(line, "Threads:", 8) != 0 &&
		    strncmp(line, "VmSize:", 7) != 0 &&
		    strncmp(line, "VmRSS:", 6) != 0)
			continue;
		n = strlen(line);
		while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
		fprintf(out, "%s\n", line);
	}
	fclose(f);

	/* command line (NUL-separated -> spaces) */
	snprintf(path, sizeof(path), "/proc/%d/cmdline", (int)pid);
	f = fopen(path, "r");
	if (f) {
		got = fread(line, 1, sizeof(line) - 1, f);
		fclose(f);
		line[got] = 0;
		for (i = 0; i < got; i++) if (line[i] == 0) line[i] = ' ';
		fprintf(out, "cmdline     : %s\n", line);
	}

	/* fd count + first few fd targets (leak diagnosis) */
	snprintf(path, sizeof(path), "/proc/%d/fd", (int)pid);
	d = opendir(path);
	if (d) {
		while ((e = readdir(d)) != NULL) {
			if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
			count++;
		}
		fprintf(out, "fd-count    : %d\n", count);
		rewinddir(d);
		{
			int shown = 0;
			while ((e = readdir(d)) != NULL && shown < 16) {
				char link[512], target[256];
				ssize_t nlink;
				if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
				snprintf(link, sizeof(link), "%s/%s", path, e->d_name);
				nlink = readlink(link, target, sizeof(target) - 1);
				if (nlink > 0) {
					target[nlink] = 0;
					fprintf(out, "fd[%s]      : %s\n", e->d_name, target);
					shown++;
				}
			}
		}
		closedir(d);
	} else {
		fprintf(out, "fd-count    : unavailable\n");
	}
	return 0;
}

int telemetry_network(FILE *out, const char *ifname)
{
	char path[256];
	char buf[64];
	char cmd[256];
	unsigned int lport;
	char st[3];
	int counts[256] = {0};
	int listen_ports[64];
	int nlisten = 0;
	FILE *f;
	char line[512];

	if (ifname == NULL || ifname[0] == 0) ifname = "eth0";

	fprintf(out, "\n===== [3] NETWORK =====\n");

	/* all interfaces with carrier/operstate */
	fprintf(out, "-- interfaces --\n");
	{
		DIR *d = opendir("/sys/class/net");
		struct dirent *e;
		if (d) {
			while ((e = readdir(d)) != NULL) {
				char c[16], op[64];
				if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
				c[0] = op[0] = 0;
				snprintf(path, sizeof(path), "/sys/class/net/%s/carrier", e->d_name);
				telemetry_read_value(path, c, sizeof(c));
				snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", e->d_name);
				telemetry_read_value(path, op, sizeof(op));
				fprintf(out, "%-12s carrier=%s operstate=%s\n",
				        e->d_name, c[0] ? c : "?", op[0] ? op : "?");
			}
			closedir(d);
		}
	}

	fprintf(out, "-- %s statistics --\n", ifname);
	snprintf(path, sizeof(path), "/sys/class/net/%s/carrier", ifname);
	if (telemetry_read_value(path, buf, sizeof(buf)) == 0)
		fprintf(out, "carrier     : %s (0=down 1=up)\n", buf);
	snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", ifname);
	if (telemetry_read_value(path, buf, sizeof(buf)) == 0)
		fprintf(out, "operstate   : %s\n", buf);

	{
		static const struct { const char *f; const char *l; } stats[] = {
			{"rx_bytes", "rx-bytes"}, {"tx_bytes", "tx-bytes"},
			{"rx_errors", "rx-errors"}, {"tx_errors", "tx-errors"},
			{"rx_dropped", "rx-dropped"}, {"tx_dropped", "tx-dropped"},
		};
		size_t i;
		for (i = 0; i < sizeof(stats) / sizeof(stats[0]); i++) {
			snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/%s",
			         ifname, stats[i].f);
			if (telemetry_read_value(path, buf, sizeof(buf)) == 0)
				fprintf(out, "%-12s : %s\n", stats[i].l, buf);
		}
	}

	fprintf(out, "-- ip address --\n");
	snprintf(cmd, sizeof(cmd), "ip -4 addr show dev %s 2>/dev/null", ifname);
	telemetry_run(out, cmd);
	fprintf(out, "-- routes --\n");
	telemetry_run(out, "ip route show 2>/dev/null");
	fprintf(out, "-- neighbors (arp) --\n");
	telemetry_run(out, "ip neigh show 2>/dev/null");
	fprintf(out, "-- dns (resolv.conf) --\n");
	telemetry_dump_file(out, "/etc/resolv.conf");
	fprintf(out, "-- all counters (/proc/net/dev) --\n");
	telemetry_dump_file(out, "/proc/net/dev");
	fprintf(out, "-- socket usage --\n");
	telemetry_dump_file(out, "/proc/net/sockstat");

	/* TCP state histogram + listening ports */
	fprintf(out, "-- tcp states --\n");
	f = fopen("/proc/net/tcp", "r");
	if (f) {
		if (fgets(line, sizeof(line), f) == NULL) { /* skip header */
			fclose(f);
			return 0;
		}
		while (fgets(line, sizeof(line), f)) {
			if (sscanf(line, "%*u: %*x:%x %*x:%*x %2s", &lport, st) != 2)
				continue;
			if (st[0] == 0 || st[1] == 0) continue;
			counts[telemetry_hex2int(st[0]) * 16 + telemetry_hex2int(st[1])]++;
			if (strcmp(st, "0A") == 0 && nlisten < 64)
				listen_ports[nlisten++] = (int)lport;
		}
		fclose(f);

		fprintf(out, "tcp         : ");
		{
			int i;
			for (i = 0; i < 256; i++) {
				char nm[3];
				if (counts[i] == 0) continue;
				nm[0] = "0123456789ABCDEF"[i / 16];
				nm[1] = "0123456789ABCDEF"[i % 16];
				nm[2] = 0;
				fprintf(out, "%s=%d ", tcp_state_name(nm), counts[i]);
			}
		}
		fprintf(out, "\n");

		if (nlisten > 0) {
			int i;
			fprintf(out, "listen      :");
			for (i = 0; i < nlisten; i++)
				fprintf(out, " %d", listen_ports[i]);
			fprintf(out, "\n");
		}
	}
	return 0;
}

int telemetry_storage(FILE *out)
{
	FILE *f;
	char line[512];

	fprintf(out, "\n===== [4] STORAGE =====\n");

	f = fopen("/proc/mounts", "r");
	if (!f) return -1;
	while (fgets(line, sizeof(line), f)) {
		char dev[256], mnt[256], type[64];
		struct statvfs sv;
		if (sscanf(line, "%255s %255s %63s", dev, mnt, type) != 3)
			continue;
		if (telemetry_is_virtual_fs(type)) continue;
		if (statvfs(mnt, &sv) != 0) continue;
		{
			unsigned long long bsize = sv.f_frsize ? sv.f_frsize : sv.f_bsize;
			unsigned long long total = (unsigned long long)sv.f_blocks * bsize;
			unsigned long long avail = (unsigned long long)sv.f_bavail * bsize;
			unsigned long long used = total - (unsigned long long)sv.f_bfree * bsize;
			fprintf(out, "%-16s %-16s %-8s total=%lluMB avail=%lluMB used=%lluMB\n",
			        dev, mnt, type,
			        total / 1048576ULL, avail / 1048576ULL, used / 1048576ULL);
		}
	}
	fclose(f);
	return 0;
}

int telemetry_dmesg(FILE *out, int tail_lines)
{
	char cmd[128];

	fprintf(out, "\n===== [5] KERNEL LOG (dmesg) =====\n");

	if (tail_lines > 0)
		snprintf(cmd, sizeof(cmd), "dmesg 2>/dev/null | tail -n %d", tail_lines);
	else
		snprintf(cmd, sizeof(cmd), "dmesg 2>/dev/null");
	return telemetry_run(out, cmd);
}

int telemetry_kernel(FILE *out)
{
	fprintf(out, "\n===== [6] KERNEL / DRIVERS =====\n");

	fprintf(out, "-- loaded modules --\n");
	telemetry_dump_file(out, "/proc/modules");
	fprintf(out, "-- interrupts --\n");
	telemetry_dump_file(out, "/proc/interrupts");
	return 0;
}

int telemetry_thermal(FILE *out)
{
	DIR *d;
	struct dirent *e;
	char path[256], buf[64], type[64];

	fprintf(out, "\n===== [7] THERMAL / POWER =====\n");

	d = opendir("/sys/class/thermal");
	if (d) {
		while ((e = readdir(d)) != NULL) {
			if (strncmp(e->d_name, "thermal_zone", 12) != 0) continue;
			type[0] = buf[0] = 0;
			snprintf(path, sizeof(path), "/sys/class/thermal/%s/type", e->d_name);
			telemetry_read_value(path, type, sizeof(type));
			snprintf(path, sizeof(path), "/sys/class/thermal/%s/temp", e->d_name);
			telemetry_read_value(path, buf, sizeof(buf));
			if (buf[0]) {
				long t = atol(buf);
				fprintf(out, "%-16s : %ld.%ld C\n",
				        type[0] ? type : e->d_name, t / 1000, (t % 1000) / 100);
			}
		}
		closedir(d);
	} else {
		fprintf(out, "thermal     : no /sys/class/thermal (unsupported)\n");
	}
	return 0;
}

/* ---- snapshot ------------------------------------------------------------ */

int telemetry_collect(FILE *out, pid_t pid, const char *ifname, telemetry_extra_fn extra)
{
	int rc = 0;

	rc |= telemetry_system(out);
	rc |= telemetry_process(out, pid);
	rc |= telemetry_network(out, ifname);
	rc |= telemetry_storage(out);
	rc |= telemetry_dmesg(out, 100);
	rc |= telemetry_kernel(out);
	rc |= telemetry_thermal(out);

	if (extra != NULL) {
		fprintf(out, "\n===== [8] DEVICE-SPECIFIC =====\n");
		rc |= extra(out);
	}

	fprintf(out, "\n===== end of snapshot =====\n");
	return rc ? -1 : 0;
}

/* Keep only the newest `keep` snap_*.txt files in `dir`. */
static int telemetry_rotate(const char *dir, int keep)
{
	DIR *d;
	struct dirent *e;
	char path[512];
	telemetry_file_t files[512];
	int n = 0, i, j;

	if (keep <= 0) return 0;

	d = opendir(dir);
	if (!d) return -1;

	while ((e = readdir(d)) != NULL && n < 512) {
		struct stat st;
		if (strncmp(e->d_name, "snap_", 5) != 0) continue;
		snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
		if (stat(path, &st) != 0) continue;
		snprintf(files[n].path, sizeof(files[n].path), "%s", path);
		files[n].mt = st.st_mtime;
		n++;
	}
	closedir(d);

	/* bubble sort by mtime descending (newest first) */
	for (i = 0; i < n - 1; i++) {
		for (j = i + 1; j < n; j++) {
			if (files[j].mt > files[i].mt) {
				telemetry_file_t tmp = files[i];
				files[i] = files[j];
				files[j] = tmp;
			}
		}
	}

	for (i = keep; i < n; i++)
		remove(files[i].path);

	return 0;
}

int telemetry_snapshot(const char *dir, int keep, pid_t pid,
                       const char *ifname, telemetry_extra_fn extra)
{
	char path[600];
	char name[64];
	FILE *f;
	time_t t = time(NULL);
	struct tm tmv;
	int rc;

	if (dir == NULL || dir[0] == 0) return -1;

	mkdir(dir, 0755); /* ignore EEXIST */

	localtime_r(&t, &tmv);
	strftime(name, sizeof(name), "snap_%Y%m%d_%H%M%S.txt", &tmv);
	snprintf(path, sizeof(path), "%s/%s", dir, name);

	f = fopen(path, "w");
	if (!f) return -1;

	fprintf(f, "=== device maintenance snapshot : %s ===\n", path);
	rc = telemetry_collect(f, pid, ifname, extra);
	fclose(f);

	if (rc != 0) remove(path);
	else telemetry_rotate(dir, keep);

	return rc;
}
