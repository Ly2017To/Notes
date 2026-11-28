# Linux Embedded Device Maintenance Telemetry

A minimal, dependency-light collection of runtime information for Linux
embedded devices (ARM / busybox). It gathers the data an on-site engineer
needs to diagnose the most common field issues: network outages, memory /
fd leaks, process hangs, storage exhaustion and driver errors.

The code is designed to be dropped into an existing C project. It only reads
`/proc` and `/sys` and invokes standard tools (`ip`, `dmesg`). No third-party
libraries are required.

---

## 1. Checklist

### 1.1 System identity & health

| Item | Source | Maintenance purpose |
|---|---|---|
| Kernel release / version | `uname()` | Pin the exact kernel/driver build |
| Hostname | `gethostname()` | Identify the unit in a fleet |
| Uptime / idle time | `/proc/uptime` | Detect unexpected reboots, runtime |
| Load average | `/proc/loadavg` | CPU overload / hang |
| Boot command line | `/proc/cmdline` | Boot parameters, rootfs selection |
| CPU model / core count | `/proc/cpuinfo` | Hardware platform, core count |
| Memory (total/free/available) | `/proc/meminfo` | Memory leak, OOM risk |
| Swap (total/free) | `/proc/meminfo` | Swap pressure |
| Wall-clock time | `time()` | Align events with server logs |

### 1.2 Process resources (the application process)

| Item | Source | Maintenance purpose |
|---|---|---|
| Name / state | `/proc/<pid>/status` | Zombie / sleep / running |
| Thread count | `/proc/<pid>/status` | Thread leak |
| Virtual / resident memory | `/proc/<pid>/status` (`VmSize`, `VmRSS`) | Memory footprint growth |
| Command line | `/proc/<pid>/cmdline` | Confirm which binary/args are running |
| Open fd count | `/proc/<pid>/fd` | fd leak (unclosed sockets/files) |
| fd targets | `/proc/<pid>/fd` symlinks | Which sockets/files are leaked |

### 1.3 Network

| Item | Source | Maintenance purpose |
|---|---|---|
| All interfaces (carrier/operstate) | `/sys/class/net/*` | Overview of every NIC |
| Physical link (carrier) | `/sys/class/net/<if>/carrier` | L1 up/down |
| Operstate | `/sys/class/net/<if>/operstate` | Admin state |
| RX/TX/drop/error counters | `/sys/class/net/<if>/statistics/*` | Packet loss, driver errors |
| All-interface counters | `/proc/net/dev` | Cross-NIC comparison |
| IP address | `ip -4 addr show` | Mis-configuration |
| Routes | `ip route show` | Missing/static routes |
| Neighbors (ARP) | `ip neigh show` | L2 reachability |
| DNS config | `/etc/resolv.conf` | Name resolution |
| Socket usage | `/proc/net/sockstat` | Socket leak |
| TCP state histogram | `/proc/net/tcp` | TIME_WAIT storm, connection hang |
| Listening ports | `/proc/net/tcp` (state `0A`) | Service actually listening |

### 1.4 Storage

| Item | Source | Maintenance purpose |
|---|---|---|
| Mount points | `/proc/mounts` | Verify persistent partitions |
| Free/total space | `statvfs()` | SD card / flash full |

### 1.5 Kernel log & drivers

| Item | Source | Maintenance purpose |
|---|---|---|
| Tail of kernel log | `dmesg` | Driver errors, PHY/MDIO issues |
| Loaded modules | `/proc/modules` | Which drivers are loaded |
| Interrupt counters | `/proc/interrupts` | Interrupt storm, driver IRQ issues |

### 1.6 Thermal / power

| Item | Source | Maintenance purpose |
|---|---|---|
| Thermal zone temperature | `/sys/class/thermal/thermal_zone*/temp` | Overheating |

### 1.7 Device-specific (extensible)

| Item | Source | Maintenance purpose |
|---|---|---|
| FPGA registers, sensors, voltage | user callback | Vendor-specific diagnostics |

The device-specific part is injected through an optional callback
(`telemetry_extra_fn`) so the core stays generic.

---

## 2. Public API reference

Every API writes plain text to a `FILE *` stream and returns `0` on success,
non-zero on failure. They are best-effort: a failure never aborts the process,
and partial output is still written.

### 2.1 `telemetry_system`

```c
int telemetry_system(FILE *out);
```

Collects system identity and health: kernel release, hostname, current time,
uptime, load average, boot command line, CPU model/core count, memory and swap.

```c
telemetry_system(stdout);                 /* print to console */
telemetry_system(logfile);                /* append to an open log file */
```

### 2.2 `telemetry_process`

```c
int telemetry_process(FILE *out, pid_t pid);
```

Collects one process: name, state, thread count, virtual/resident memory,
command line, open fd count and the first few fd targets (socket/files).
`pid <= 0` means "the calling process" (`getpid()`).

```c
telemetry_process(stdout, getpid());      /* the current process */
telemetry_process(stdout, 1234);          /* a specific process */
```

### 2.3 `telemetry_network`

```c
int telemetry_network(FILE *out, const char *ifname);
```

Collects network state: all interfaces with carrier/operstate, the chosen
interface's counters, IP/route/ARP/DNS, per-interface counters, socket usage
and a TCP state histogram with listening ports. `ifname == NULL` defaults to
`"eth0"`.

```c
telemetry_network(stdout, "eth0");
telemetry_network(stdout, NULL);          /* uses "eth0" */
```

### 2.4 `telemetry_storage`

```c
int telemetry_storage(FILE *out);
```

Lists real (non-virtual) filesystem mounts with total/available/used space.

```c
telemetry_storage(stdout);
```

### 2.5 `telemetry_dmesg`

```c
int telemetry_dmesg(FILE *out, int tail_lines);
```

Dumps the kernel ring buffer. `tail_lines > 0` keeps only the last N lines
(relies on `tail`); `tail_lines <= 0` dumps everything.

```c
telemetry_dmesg(stdout, 100);             /* last 100 lines */
telemetry_dmesg(stdout, 0);               /* full buffer */
```

### 2.6 `telemetry_kernel`

```c
int telemetry_kernel(FILE *out);
```

Collects driver/kernel diagnostics: loaded modules and interrupt counters.

```c
telemetry_kernel(stdout);
```

### 2.7 `telemetry_thermal`

```c
int telemetry_thermal(FILE *out);
```

Collects thermal zone temperatures (`/sys/class/thermal`), if the platform
provides them.

```c
telemetry_thermal(stdout);
```

### 2.8 `telemetry_collect`

```c
int telemetry_collect(FILE *out, pid_t pid, const char *ifname,
                      telemetry_extra_fn extra);
```

Runs the full snapshot (system, process, network, storage, dmesg, kernel,
thermal and the optional device-specific callback) into an already-open
stream. This is the usual entry point when you already own a stream.

```c
telemetry_collect(stdout, getpid(), "eth0", NULL);
telemetry_collect(logfile, getpid(), "eth0", my_device_extra);
```

### 2.9 `telemetry_snapshot`

```c
int telemetry_snapshot(const char *dir, int keep, pid_t pid,
                       const char *ifname, telemetry_extra_fn extra);
```

Collects a full snapshot and writes it to a new file under `dir`, keeping only
the newest `keep` files. This is the usual entry point for on-site evidence
capture.

```c
/* Write to /mnt/card/netdiag, keep the latest 20 snapshots. */
telemetry_snapshot("/mnt/card/netdiag", 20, getpid(), "eth0", NULL);
```

### 2.10 `telemetry_extra_fn` (optional callback)

```c
typedef int (*telemetry_extra_fn)(FILE *out);

int my_device_extra(FILE *out)
{
    /* e.g. dump FPGA registers / sensors / voltage */
    fprintf(out, "fpga-status : ok\n");
    return 0;
}
```

Pass `NULL` when no device-specific data is needed.

---

## 3. Integration

```c
#include "device_telemetry.h"

/* Snapshot before a recovery action (network reset / restart / reboot),
   matching the "evidence before acting" pattern of the NETDIAG module. */
telemetry_snapshot("/mnt/card/netdiag", 20, getpid(), "eth0", my_device_extra);

/* Or dump to an already-open stream. */
telemetry_collect(stdout, getpid(), "eth0", my_device_extra);
```

A typical call site is right before a recovery action so evidence is captured
first.

---

## 4. Building & cross-platform

### 4.1 Build

```sh
# native
gcc -std=gnu99 -Wall -Wextra -O2 -o telemetry telemetry_main.c device_telemetry.c

# cross (ARM - adjust the toolchain prefix to your SDK)
arm-linux-gnueabihf-gcc -std=gnu99 -Wall -Wextra -O2 \
    -o telemetry telemetry_main.c device_telemetry.c
```

### 4.2 Run (smoke test)

```sh
./telemetry                              # one snapshot to stdout
./telemetry /mnt/card/netdiag 20         # write a file, keep the newest 20
./telemetry /mnt/card/netdiag 20 eth0 1234
```

### 4.3 Portability notes

- POSIX.1-2008 is requested via `_POSIX_C_SOURCE 200809L` before any include,
  so `localtime_r`, `readlink`, `statvfs`, `popen` and friends resolve the
  same on glibc, musl and uClibc.
- Only C99 features are used; comments are `/* */` (no `//`), no `stdint.h`
  dependency.
- `statvfs.f_frsize` may be 0 on some libc; the code falls back to `f_bsize`.
- Runtime tools required: `ip`, `dmesg`, `tail` (all present in busybox).
- Links against libc only; no third-party libraries.

## 5. Snapshot policy

- Files are named `snap_YYYYMMDD_HHMMSS.txt` inside the given directory.
- Only the newest `keep` files are retained; older ones are removed.
- Every section is written even if one collector fails (best-effort).

---

## 6. Files

| File | Purpose |
|---|---|
| `device_telemetry.h` | Public API |
| `device_telemetry.c` | Implementation (drop into the build) |
| `telemetry_main.c` | Command-line example / smoke test |
