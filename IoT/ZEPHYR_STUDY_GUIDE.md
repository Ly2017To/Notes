# Zephyr RTOS Source Study Guide

**Version:** 4.3.99 development tree (`main`), SDK version `1.0.0`  
**Source:** `d:/zephyr-main` (this checkout)  
**License:** Apache-2.0 for the Zephyr code; imported modules carry their own licenses (see `LICENSES/` and `REUSE.toml`).

> The `VERSION` file contains `VERSION_MAJOR = 4`, `VERSION_MINOR = 3`, `PATCHLEVEL = 99`,
> `VERSION_TWEAK = 0` and an empty `EXTRAVERSION`. Patchlevel 99 means this checkout is a
> post-4.3 development snapshot, not a tagged release. All paths in this guide are relative
> to the repository root unless stated otherwise.

---

## 1. How to Use This Guide

This guide is written for developers who want to understand the Zephyr source tree rather
than only use its APIs. A productive reading order is:

1. Build and run `samples/hello_world` (Section 8) to get a working loop.
2. Read the repository map and architecture overview (Sections 2-3).
3. Learn the build/configuration pipeline: west, CMake, Kconfig, devicetree (Section 4).
4. Study the kernel implementation (Section 5).
5. Study the device model, drivers and subsystems (Sections 6-7).
6. Follow the source reading roadmap (Section 9) for a file-by-file deep dive.

Each section points to concrete files in this checkout so that claims can be verified.

The guide was reviewed a second time from two perspectives. Sections 12 and 13 add an
architect's and a developer's verification checklist, respectively; corrections found in
that pass have already been integrated into the main text.

---

## 2. Snapshot at a Glance

### 2.1 Scale and scope

| Item | Evidence in this checkout |
|---|---|
| Version | `VERSION` (4.3.99), `SDK_VERSION` (1.0.0), `version.h.in` |
| Workspace manifest | `west.yml`: pinned revisions for HALs, libraries, bootloaders, TEE, tools |
| Architectures | `arch/`: `arc`, `arm`, `arm64`, `common`, `mips`, `posix`, `riscv`, `rx`, `sparc`, `x86`, `xtensa` |
| SoC families/vendors | `soc/`: about 58 directories (e.g. `nordic`, `st`, `nxp`, `espressif`, `riscv`), `soc/Kconfig.v2` (HWMv2) |
| Boards | `boards/`: board definitions, Kconfig defconfigs, DTS, documentation |
| Kernel sources | `kernel/`: more than 50 `.c` files plus `Kconfig`, `Kconfig.smp`, `Kconfig.device`, ... |
| Driver classes | `drivers/`: 50+ classes selected by `CONFIG_*` in `drivers/CMakeLists.txt` |
| Subsystems | `subsys/`: about 53 top-level directories, listed in `subsys/CMakeLists.txt` |
| Devicetree bindings | `dts/bindings/`: 132 top-level entries, mostly directories (`gpio/`, `sensor/`, `i2c/`, ...) plus `binding-types.txt` and `vendor-prefixes.txt` |
| Tests and samples | `tests/` and `samples/`, driven by `sample.yaml` / `testcase.yaml` and `scripts/twister` |

### 2.2 Top-level repository map

| Path | Role |
|---|---|
| `arch/` | Architecture-specific startup, context switching, interrupt and MMU/MPU code |
| `boards/` | Board defconfigs, base DTS, board docs and board-specific overlays |
| `cmake/` | CMake modules: Kconfig, DTS, extensions, snippets, west integration, toolchains |
| `doc/` | Sphinx documentation: `introduction/`, `develop/`, `build/`, `kernel/`, `hardware/`, `connectivity/`, `services/`, `security/`, `contribute/` |
| `drivers/` | Device drivers grouped by Zephyr driver API class |
| `dts/` | Common DTS fragments and YAML bindings describing hardware nodes |
| `include/zephyr/` | Public APIs: `kernel.h`, `device.h`, `devicetree.h`, per-subsystem headers |
| `kernel/` | Core kernel: scheduler, threads, IPC, timers, memory, userspace |
| `lib/` | Library code: libc integration, crypto helpers, formatting, POSIX support |
| `modules/` | Local placeholders/definitions for external modules pulled in by west |
| `samples/` | Minimal example applications (`hello_world`, `basic/blinky`, `basic/threads`, ...) |
| `scripts/` | Python tooling: `twister`, west commands, DTS/Kconfig generators, CI helpers |
| `share/` | CMake package templates and tooling support files |
| `snippets/` | Reusable configuration/DTS fragments activated with `west build -S` |
| `soc/` | SoC family/series support in the Hardware Model v2 (HWMv2) layout |
| `subsys/` | Subsystems: networking, Bluetooth, filesystem, logging, shell, PM, zbus, ... |
| `tests/` | Unit/integration tests with `testcase.yaml` metadata |
| Root files | `CMakeLists.txt`, `Kconfig`, `Kconfig.zephyr`, `Kconfig.constants`, `west.yml` |

---

## 3. Architecture Overview

Zephyr is a *configurable, single-image-first* RTOS. The application, kernel, drivers and
subsystems are compiled together into one image, with unused functionality removed at
compile time via Kconfig.

```
   Application                 src/main.c, prj.conf, app.overlay
        |                      public API: include/zephyr/*.h
        v
   Kernel + services           kernel/  (threads, scheduler, IPC, timers, memory)
                               subsys/  (net, BT, FS, logging, shell, PM, zbus, ...)
        |                      device model: include/zephyr/device.h
        v
   Drivers                     drivers/ (gpio, i2c, spi, uart, sensor, flash, ...)
        |                      hardware description: devicetree + bindings
        v
   SoC / Board / Arch          soc/, boards/, arch/
        |
        +-- external modules   modules/ (HALs, mbedTLS, LVGL, TF-M, OpenThread, ...)
```

There are two complementary views:

- **Build-time architecture:** west manages a multi-repository workspace; CMake orchestrates
  the build; Kconfig selects features; devicetree describes hardware; generated headers and
  linker scripts feed the compiler. Details in Section 4.
- **Run-time architecture:** threads and ISRs execute kernel services; drivers are instances
  of devicetree nodes; subsystems layer protocols and services above the kernel. Details in
  Sections 5-7.

Key design properties (from `doc/introduction/index.rst`):

- Small-footprint, priority-based kernel with cooperative and preemptive threads,
  optional round-robin time slicing, EDF and Meta IRQ scheduling.
- Compile-time resource definition to reduce RAM/ROM use.
- Configurable memory protection: MPU/MMU, stack guards, userspace, memory domains,
  kernel object permission tracking.
- Consistent device driver model and devicetree-based hardware description.
- Native networking (BSD sockets, MQTT, DNS, LwM2M) and Bluetooth LE/Mesh stacks.
- Native simulation boards (`native_sim`) and emulator targets (`qemu_x86`, `qemu_riscv32`, ...).

---

## 4. Build System and Configuration

### 4.1 Workspace management with west

`west.yml` is the manifest of the upstream workspace. It pins revisions for vendor HALs,
libraries, bootloaders and tools, and uses groups (`hal`, `fs`, `crypto`, `tee`, `debug`,
`tools`, `babblesim`, `optional`, `testing`) to control what is fetched. The default
`group-filter` excludes `babblesim`, `optional` and `testing`.

Typical setup (commands from `doc/develop/getting_started/index.rst`):

```sh
# Linux / macOS
west init ~/zephyrproject
cd ~/zephyrproject
west update
west zephyr-export
west packages pip --install
```

```bat
:: Windows
west init zephyrproject
cd zephyrproject
west update
```

`zephyr-env.sh` / `zephyr-env.cmd` at the repository root set `ZEPHYR_BASE` and add scripts
to `PATH`. `west zephyr-export` registers the Zephyr CMake package so that
`find_package(Zephyr)` works without a hint.

### 4.2 Anatomy of an application

A conventional application has this layout (`doc/develop/application/index.rst`):

```
my_app/
  CMakeLists.txt        # entry point for the Zephyr CMake package
  prj.conf              # Kconfig fragment (feature switches)
  app.overlay           # devicetree overlay (hardware additions)
  VERSION               # optional application version
  src/main.c
  boards/<board>.conf   # optional board-specific Kconfig fragment
  boards/<board>.overlay
```

The smallest possible `CMakeLists.txt` (from `samples/hello_world/CMakeLists.txt`):

```cmake
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(hello_world)
target_sources(app PRIVATE src/main.c)
```

`find_package(Zephyr)` loads the package from `share/cmake` and the modules under `cmake/`.
The application source is attached to the `app` target; the build system combines it with
the `zephyr` library (kernel, drivers, subsystems enabled by Kconfig).

Configuration files are discovered in this order (`cmake/modules/configuration_files.cmake`):

1. `prj.conf` (or `prj_<FILE_SUFFIX>.conf`) as the base Kconfig fragment.
2. Kconfig fragments under `socs/` (qualifier-aware) and `boards/` for the selected target.
3. Devicetree overlays under `socs/` then `boards/`; if none are found, `<BOARD>.overlay`,
   then `app.overlay`.
4. `EXTRA_CONF_FILE` / `EXTRA_DTC_OVERLAY_FILE` are appended and take precedence.

`CONF_FILE` and `DTC_OVERLAY_FILE` can be set explicitly (e.g. `-DCONF_FILE=...`) to replace
automatic discovery. `FILE_SUFFIX` (from a snippet or `-DFILE_SUFFIX=...`) selects suffixed
variants such as `prj_mouse.conf` and `boards/<board>_mouse.overlay`.

### 4.3 CMake pipeline

- `cmake/modules/` contains the real build logic, notably `kconfig.cmake`, `dts.cmake`,
  `configuration_files.cmake`, `kernel.cmake`, `snippets.cmake`, `zephyr_module.cmake`.
- `zephyr_interface` is an INTERFACE library carrying global compile options; all Zephyr
  libraries, including `zephyr`, link against it (`CMakeLists.txt:112-120`).
- The build can use up to **three linker stages** (`CMakeLists.txt:44-92`):
  - `zephyr_pre0`: first link; section sizes/addresses may still change.
  - `zephyr_pre1`: second link; section sizes are fixed (needed for generated device
    dependency structures, ISR tables, syscall/kernel-object hash tables and memory
    partitions).
  - `zephyr_final`: final ELF image (`zephyr.elf`, plus `zephyr.hex`/`zephyr.bin` as configured).
  A single-stage build maps `zephyr_pre0` directly to `zephyr_final`.

### 4.4 Kconfig

The configuration chain is (`Kconfig`, `Kconfig.zephyr`):

```
Kconfig -> Kconfig.zephyr
        -> Kconfig.constants
        -> dts/Kconfig
        -> shield / board / SoC / toolchain Kconfig.defconfig
        -> boards/Kconfig, soc/Kconfig, arch/Kconfig
        -> kernel/Kconfig, drivers/Kconfig, lib/Kconfig, subsys/Kconfig
```

Outputs:

- `<build>/.config`: merged configuration, imported into CMake.
- `<build>/zephyr/include/generated/zephyr/autoconf.h`: `CONFIG_*` macros for C code.

Interactive configuration:

```sh
west build -t menuconfig          # text UI
west build -t guiconfig          # graphical UI
```

Representative kernel options and their source locations:

| Option | Location / meaning |
|---|---|
| `CONFIG_MULTITHREADING` | `kernel/Kconfig`: default `y`; `n` gives a single main thread plus interrupts |
| `CONFIG_NUM_COOP_PRIORITIES` / `CONFIG_NUM_PREEMPT_PRIORITIES` | `kernel/Kconfig`: defaults 16 / 15 |
| `CONFIG_PREEMPT_ENABLED` | derived from non-zero preempt priorities |
| `CONFIG_SCHED_SIMPLE` / `CONFIG_SCHED_SCALABLE` / `CONFIG_SCHED_MULTIQ` | ready-queue implementation |
| `CONFIG_TIMESLICING` | round-robin preemption between equal-priority threads |
| `CONFIG_TICKLESS_KERNEL` | event-driven, no periodic system tick (requires `TICKLESS_CAPABLE`) |
| `CONFIG_SMP` | `kernel/Kconfig.smp`: multi-core scheduling |
| `CONFIG_USERSPACE` | `arch/Kconfig`: userspace + syscall validation, requires MPU/MMU support |
| `CONFIG_HEAP_MEM_POOL_SIZE` | size of the system heap (default 0) |

### 4.5 Devicetree

Hardware is described by DTS files, not by C macros:

- `dts/common/` provides base fragments such as `skeleton.dtsi`.
- `dts/bindings/` contains YAML schemas keyed by `compatible`.
- Board DTS and application overlays add/modify nodes.
- The build validates nodes against bindings and generates
  `<build>/zephyr/zephyr.dts` and
  `<build>/zephyr/include/generated/zephyr/devicetree_generated.h`,
  consumed by `include/zephyr/devicetree.h`.

Overlay search order when `DTC_OVERLAY_FILE` is not set
(`doc/build/dts/howtos.rst:237-258`, `cmake/modules/configuration_files.cmake:66-96`):

```
socs/<SOC>_<BOARD_QUALIFIERS>.overlay
  -> boards/<BOARD>.overlay
  -> boards/<BOARD>_<revision>.overlay
  -> <BOARD>.overlay          (only if nothing was found above)
  -> app.overlay              (only if nothing was found above)
```

Discovery stops at the first level that yields files. `EXTRA_DTC_OVERLAY_FILE` is appended
to the discovered list and has higher precedence; files inside `DTC_OVERLAY_FILE` are
processed in the order listed. Example:

```sh
west build -b reel_board -- -DDTC_OVERLAY_FILE=enable-modem.overlay
```

### 4.6 Snippets and sysbuild

- A snippet is a named, composable set of config/DTS additions defined by `snippet.yml`.
- Use `west build -S foo app`, or multiple snippets: `west build -S foo -S bar app`.
- `snippet.yml` may append to `EXTRA_CONF_FILE` and `EXTRA_DTC_OVERLAY_FILE`
  (`cmake/modules/snippets.cmake`, `scripts/snippets.py`).
- Sysbuild (see `doc/build/sysbuild/`) is a higher-level CMake/Kconfig layer that manages one
  or more Zephyr build systems, called *domains*. Variables are namespaced to a domain
  (`BOARD` may be shared); each domain's `runners.yaml` is aggregated into `domains.yaml` for
  flashing and debugging. It can build an application together with MCUboot or TF-M.
- Prefixed targets configure a specific domain, e.g. `ninja sysbuild_menuconfig` or
  `make mcuboot_menuconfig`; use `west flash --domain <name>` and
  `west debug --domain <name>`.

### 4.7 Testing with twister

`scripts/twister` scans `testcase.yaml` / `sample.yaml`, selects platforms, builds, and runs
tests on emulators or connected hardware.

```sh
source zephyr-env.sh
./scripts/twister                         # default smoke matrix
./scripts/twister --all --enable-slow     # full suite
./scripts/twister -p qemu_riscv32 -s tests/kernel/interrupt/arch.shared_interrupt
```

`-s` (also `--test` / `--scenario`) filters to one test scenario, identified by
`path/relative/to/Zephyr/base/section.subsection` or just `section.subsection`
(`scripts/pylib/twister/twisterlib/environment.py:330-335`). Tests are discovered through
`testcase.yaml` / `sample.yaml` entries in the `tests:` section.

On Windows: `zephyr-env.cmd` then `python .\scripts\twister`.

---

## 5. Kernel Architecture

Implementation lives in `kernel/`; public APIs are in `include/zephyr/kernel.h` and
`include/zephyr/kernel/` (`thread.h`, `thread_stack.h`, `mm.h`, `obj_core.h`, `smp.h`,
`stats.h`, `internal/mm.h`, `mm/demand_paging.h`).

### 5.1 Execution contexts and priorities

`include/zephyr/kernel.h` defines the context enum `K_ISR`, `K_COOP_THREAD`,
`K_PREEMPT_THREAD` and priority helpers:

- `K_PRIO_COOP(n)` — cooperative priority (negative internal priority).
- `K_PRIO_PREEMPT(n)` — preemptible priority.
- `K_IDLE_PRIO` — idle thread priority.

Scheduling rules (`doc/kernel/services/scheduling/index.rst`,
`doc/kernel/services/threads/index.rst`):

- The scheduler always runs the highest-priority ready thread.
- Cooperative threads run until they block or yield; preemptible threads can be
  preempted by a higher-priority thread and (with `CONFIG_TIMESLICING`) by peers.
- Thread states: ready, or unready because of IPC wait, timeout, or suspension.
  "Running" is a scheduling state, not a separate thread state.
- `k_sched_lock()` / `k_sched_unlock()` temporarily disable scheduling of the current CPU.

### 5.2 Scheduler internals

Key file: `kernel/sched.c` (`_sched_spinlock`, `z_ready_thread()`, `z_unpend_thread()`,
`k_sched_lock()`, `z_swap()`, `z_swap_next_thread()`).

- Three ready-queue strategies can be selected at build time:
  `CONFIG_SCHED_SIMPLE` (linked list), `CONFIG_SCHED_SCALABLE` (red/black tree),
  `CONFIG_SCHED_MULTIQ` (traditional multi-level queue).
- Additional policies documented in `doc/introduction/index.rst`: EDF and Meta IRQ
  ("interrupt bottom half"/tasklet) scheduling.
- SMP support in `kernel/smp.c` and `kernel/ipi.c`: directed/broadcast scheduler IPIs via
  `arch_sched_directed_ipi()` / `arch_sched_broadcast_ipi()` when
  `CONFIG_SCHED_IPI_SUPPORTED` is enabled.
- Tickless operation (`CONFIG_TICKLESS_KERNEL`) replaces periodic ticks with
  timers programmed for the next deadline; `CONFIG_SYS_CLOCK_TICKS_PER_SEC` defaults
  to 10000 in tickless mode and 100 otherwise.

### 5.3 Boot and initialization

`kernel/init.c` implements `z_sys_init_run_level()` and `z_cstart()`. Initialization levels
run in this order:

```
EARLY -> PRE_KERNEL_1 -> PRE_KERNEL_2 -> POST_KERNEL -> APPLICATION -> SMP
```

- These are the `SYS_INIT()` levels defined in `include/zephyr/init.h:81-87`. Device drivers
  use a narrower subset: `DEVICE_DT_DEFINE()` accepts only `PRE_KERNEL_1`, `PRE_KERNEL_2`
  or `POST_KERNEL` (`include/zephyr/device.h:170-171`, `1270-1274`).
- `PRE_KERNEL_*` runs before the kernel is fully up; `APPLICATION` is where application
  constructors and static threads start.
- `kernel/main_weak.c` provides the default `main` thread entry; `kernel/idle.c` implements
  idle behavior (`k_cpu_idle()` APIs in `include/zephyr/kernel.h`).
- `kernel/nothread.c` and `dynamic.c` / `dynamic_disabled.c` handle the no-threading and
  dynamic-thread configurations respectively.

### 5.4 Threads and work

| Concept | Implementation | Public API examples |
|---|---|---|
| Static thread definition | `kernel/thread.c` | `K_THREAD_DEFINE()`, `K_THREAD_STACK_DEFINE()` |
| Dynamic thread creation | `kernel/thread.c` (`z_impl_k_thread_create()`) | `k_thread_create()`, `k_thread_start()`, `k_thread_abort()`, `k_thread_join()` |
| Thread metadata | `kernel/thread.c` | `k_thread_name_set()`, `k_thread_cpu_pin()`, `k_current_get()` |
| Workqueue | `kernel/work.c`, `kernel/system_work_q.c` | `k_work_submit()`, `k_work_queue_start()`, `k_work_schedule_for_queue()` |
| Thread monitoring | `kernel/thread_monitor.c` | stack usage / run-time diagnostics |

### 5.5 Synchronization and data passing

| Category | Source | APIs |
|---|---|---|
| Semaphores | `kernel/sem.c` | `K_SEM_DEFINE`, `k_sem_init/give/take` |
| Mutexes | `kernel/mutex.c` | `K_MUTEX_DEFINE`, `k_mutex_lock/unlock` (priority inheritance) |
| Condition variables | `kernel/condvar.c` | `k_condvar_wait/signal/broadcast` |
| Events | `kernel/events.c` | `K_EVENT_DEFINE`, `k_event_init`, `k_event_post`, `k_event_set`, `k_event_set_masked`, `k_event_clear`, `k_event_wait`, `k_event_wait_all`, `k_event_wait_safe`, `k_event_wait_all_safe` |
| Futures | `kernel/futex.c` | `k_futex_wait/wake` |
| Polling | `kernel/poll.c` | `k_poll()`, `K_POLL_EVENT_INITIALIZER`, `k_poll_signal` |
| Message queues | `kernel/msg_q.c` | `K_MSGQ_DEFINE`, `k_msgq_put/get` |
| Mailboxes | `kernel/mailbox.c` | `k_mbox_put/get` (variable-size, with alloc/free semantics) |
| Pipes | `kernel/pipe.c` | `k_pipe_put/get` (byte streams) |
| FIFO / LIFO / queue | `kernel/queue.c` | `K_FIFO_DEFINE`, `k_fifo_put/get`, `k_lifo_*`, `k_queue_*` |
| Stacks | `kernel/stack.c` | `K_STACK_DEFINE`, `k_stack_push/pop` |
| Timers | `kernel/timer.c`, `kernel/timeout.c`, `kernel/timeslicing.c` | `k_timer_init/start/stop`, `k_msleep()`, `k_busy_wait()` |

`doc/kernel/services/index.rst` contains a comparison table for data-passing objects,
including whether they may be used from ISRs and their overrun behavior.

### 5.6 Memory management

- `kernel/kheap.c`: dynamic heap (`k_malloc`, `k_free`, `HEAP_MEM_POOL_SIZE`).
- `kernel/mempool.c`, `kernel/mem_slab.c`: variable-size pools and fixed-size slabs.
- `kernel/stack.c`: thread-safe stack objects.
- `kernel/mem_domain.c`: memory domains for userspace thread isolation.
- `kernel/mmu.c`, `kernel/paging/statistics.c`, `include/zephyr/kernel/mm/demand_paging.h`:
  MMU support and optional demand paging.
- `doc/kernel/memory_management/` covers heaps, slabs, system memory blocks, virtual
  memory and demand paging.

### 5.7 Interrupts

`doc/kernel/services/interrupts.rst` and `kernel/fatal.c`, `kernel/irq_offload.c`:

- ISRs are registered at build time using `IRQ_CONNECT()` / `ISR_DIRECT_DECLARE()`.
- Interrupt nesting is architecture-dependent; nested interrupts require sufficient stack.
- IRQ locks disable interrupts on the local CPU (`irq_lock()`, `irq_unlock()`).
- Zero-latency interrupts: `CONFIG_ZERO_LATENCY_IRQS` + `IRQ_ZERO_LATENCY`
  bypass normal kernel interrupt masking; their handlers must not call regular kernel APIs.
- On SMP, inter-processor interrupts are handled in `kernel/ipi.c`.

### 5.8 Userspace and system calls

- `CONFIG_USERSPACE` (`arch/Kconfig`) requires `ARCH_HAS_USERSPACE`,
  `RUNTIME_ERROR_CHECKS` and `SRAM_REGION_PERMISSIONS`.
- Kernel services have paired implementations and validators, e.g. in `kernel/timer.c`:
  `z_impl_k_timer_start()` plus `z_vrfy_k_timer_start()`. Syscall metadata is generated
  during the build (`syscall_list_h_target` in top-level `CMakeLists.txt`).
- Kernel objects are tracked in `kernel/obj_core.c` / `kernel/userspace.c`
  (`k_object_create_dynamic_aligned()`, `k_object_find()`).
- Memory access is controlled by memory domains and MPU/MMU configuration; see
  `doc/kernel/usermode/` and `arch/arm/core/mpu/`.

---

## 6. Hardware Description, Device Model and Drivers

### 6.1 Devicetree macros used by application code

From `include/zephyr/devicetree.h` and `include/zephyr/drivers/gpio.h`:

- `DT_ALIAS(led0)` — get a node from an alias.
- `GPIO_DT_SPEC_GET(node, gpios)` — bundle controller pointer, pin and flags into
  `struct gpio_dt_spec`; `GPIO_DT_SPEC_GET_OR()` supplies a fallback.
- `DT_INST(inst, compat)` / `DT_INST_PROP(inst, prop)` / `DT_INST_FOREACH_STATUS_OKAY(fn)`
  — driver-side iteration over matching nodes.

A driver binds to hardware through the `compatible` chain:

```
YAML binding: compatible: "vendor,part"
        <-> driver: #define DT_DRV_COMPAT vendor_part
        <-> DT_DRV_INST(n) -> DEVICE_DT_INST_DEFINE(n, ...)
```

### 6.2 Device model

Public API: `include/zephyr/device.h`.

- `DEVICE_DT_DEFINE(node_id, init_fn, pm, data, config, level, prio, api, ...)`:
  statically define a device tied to a devicetree node.
- `DEVICE_DT_INST_DEFINE(inst, ...)`: convenience wrapper around `DT_DRV_INST(inst)`.
- `DEVICE_DT_GET(node_id)`, `DEVICE_DT_NAME_GET(node_id)`: obtain a device reference.
- `device_is_ready(dev)`: must be checked before use; availability depends on successful
  initialization.
- `struct device` carries power-management state under `CONFIG_PM_DEVICE`.

Device power management (`include/zephyr/pm/device.h`, `subsys/pm/`):

- Actions: `PM_DEVICE_ACTION_SUSPEND`, `RESUME`, `TURN_OFF`, `TURN_ON`.
- Definition macros: `PM_DEVICE_DEFINE`, `PM_DEVICE_DT_DEFINE`, `PM_DEVICE_DT_INST_DEFINE`.
- Runtime PM is controlled by `CONFIG_PM_DEVICE_RUNTIME`; entry point
  `pm_device_action_run(dev, action)`.

### 6.3 Driver classes

`drivers/CMakeLists.txt` conditionally adds classes such as: `adc`, `audio`, `bluetooth`,
`can`, `clock_control`, `console`, `counter`, `crypto`, `dac`, `display`, `dma`, `edac`,
`entropy`, `espi`, `ethernet`, `flash`, `gpio`, `i2c`, `i2s`, `i3c`, `ieee802154`, `input`,
`ipm`, `led`, `lora`, `mbox`, `memc`, `mfd`, `modem`, `pinctrl`, `pwm`, `regulator`, `rtc`,
`sdhc`, `sensor`, `serial`, `spi`, `stepper`, `timer`, `usb`, `video`, `virtio`, `watchdog`,
`wifi`, `w1`, `xen`. Classes such as `disk`, `firmware`, `interrupt_controller`, `misc`,
`pcie`, `usb_c` are always built.

### 6.4 Architecture and SoC layers

- `arch/CMakeLists.txt` selects `arch/${ARCH}`; each architecture implements startup,
  context switching, IRQ handling, and (where supported) MPU/MMU code.
- `soc/CMakeLists.txt` uses Hardware Model v2: `SOC_FAMILY`, `SOC_SERIES`, `SOC_NAME`
  determine which SoC directory is compiled; `soc/Kconfig` sources `Kconfig.v2`.
- Board selection combines a board name, revision and qualifiers; board files live in
  `boards/<vendor>/<board>/` and may be overlaid by application files.

---

## 7. Major Subsystems

`subsys/CMakeLists.txt` lists the available subsystems. Representative examples:

| Subsystem | Directory | Public API / notes |
|---|---|---|
| Networking | `subsys/net/` | `include/zephyr/net/socket.h`, `net_if.h`, `mqtt.h`, `dns_resolve.h` |
| Bluetooth | `subsys/bluetooth/` | `include/zephyr/bluetooth/bluetooth.h`, `gatt.h`, `conn.h`, `mesh.h` |
| Filesystems | `subsys/fs/` | `include/zephyr/fs/fs.h`, `littlefs.h`, `nvs.h`, `fcb.h`, `zms.h` |
| Logging | `subsys/logging/` | `include/zephyr/logging/log.h`, multiple backends and filtering |
| Shell | `subsys/shell/` | interactive commands, autocompletion, history |
| Power management | `subsys/pm/` | `include/zephyr/pm/pm.h`, `device.h`, `policy.h`, `state.h` |
| zbus | `subsys/zbus/` | publish/subscribe message bus |
| Settings | `subsys/settings/` | `include/zephyr/settings/settings.h`, persistent key/value state |
| Secure storage | `subsys/secure_storage/` | `CONFIG_SECURE_STORAGE` |
| Task watchdog | `subsys/task_wdt/` | thread-local deadline monitoring |
| Tracing / profiling | `subsys/tracing/`, `subsys/profiling/` | instrumentation hooks |
| Modbus / mgmt / ipc / rtio | `subsys/modbus/`, `mgmt/`, `ipc/`, `rtio/` | protocol and IPC frameworks |
| Sensing | `subsys/sensing/` | high-level sensor framework above `drivers/sensor/` |
| Display / framebuffer | `subsys/fb/`, `drivers/display/` | `include/zephyr/drivers/display.h` |
| USB | `subsys/usb/`, `drivers/usb/` | `include/zephyr/usb/usb_device.h` |
| TEE / TF-M | `drivers/tee/`, `include/zephyr/psa/` | TF-M and PSA integration (see `samples/tfm_integration/`) |

Security-relevant modules pinned in `west.yml`: `mbedtls`, `trusted-firmware-m`,
`trusted-firmware-a`, `tf-m-tests`, `psa-arch-tests`, plus userspace/MPU support in
`arch/` and `kernel/userspace.c`.

---

## 8. Usage: Build, Run, and Debug

### 8.1 Build and flash

```sh
# Host-independent build for a board
west build -b <BOARD> <app-directory>

# Force a clean (pristine) build
west build -p always -b <your-board-name> samples/basic/blinky

# Flash and debug the last build
west flash
west debug
west debug --runner jlink

# Run on an emulator instead of flashing hardware
west build -b qemu_x86 -t run samples/hello_world
```

Useful variants:

```sh
west build -b <BOARD> --build-dir <dir> <app>
west build -b native_sim -t run <app>   # build and run as a native process
west build -t menuconfig
west build -t guiconfig                 # graphical configuration UI
west debug --domain mcuboot             # sysbuild multi-image debug
```

### 8.2 `samples/hello_world`: the smallest application

`samples/hello_world/src/main.c`:

```c
#include <stdio.h>

int main(void)
{
    printf("Hello World! %s\n", CONFIG_BOARD_TARGET);
    return 0;
}
```

Its `prj.conf` is empty (`# nothing here`). Build with:

```sh
west build -b native_sim -t run samples/hello_world
```

`CONFIG_BOARD_TARGET` comes from `autoconf.h`; the printed board name demonstrates
how compile-time configuration reaches application code. `sample.yaml` declares a console
harness regex, so twister can verify the output automatically.

### 8.3 `samples/basic/blinky`: devicetree + GPIO driver

`prj.conf`:

```conf
CONFIG_GPIO=y
```

Complete logic of `samples/basic/blinky/src/main.c` (comments omitted, indentation
normalized):

```c
#include <stdio.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

#define SLEEP_TIME_MS 1000
#define LED0_NODE DT_ALIAS(led0)
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(LED0_NODE, gpios);

int main(void)
{
    int ret;
    bool led_state = true;

    if (!gpio_is_ready_dt(&led)) {
        return 0;
    }
    ret = gpio_pin_configure_dt(&led, GPIO_OUTPUT_ACTIVE);
    if (ret < 0) {
        return 0;
    }
    while (1) {
        ret = gpio_pin_toggle_dt(&led);
        if (ret < 0) {
            return 0;
        }
        led_state = !led_state;
        printf("LED state: %s\n", led_state ? "ON" : "OFF");
        k_msleep(SLEEP_TIME_MS);
    }
    return 0;
}
```

What this demonstrates:

- `DT_ALIAS(led0)` resolves a hardware node by alias; the board must define `led0`.
- `GPIO_DT_SPEC_GET()` converts devicetree properties into a driver-ready structure.
- `gpio_is_ready_dt()` checks initialization before use (device model rule).
- `k_msleep()` puts the main thread to sleep; the kernel schedules the idle thread meanwhile.
- Board-specific overlays can redefine the LED, e.g.
  `samples/basic/blinky/boards/nrf54h20dk_nrf54h20_cpuppr.overlay`.

### 8.4 Threads and synchronization examples

`samples/basic/threads/src/main.c` shows static threads plus a FIFO:

```c
K_FIFO_DEFINE(printk_fifo);
K_THREAD_DEFINE(blink0_id, STACKSIZE, blink0, NULL, NULL, NULL, PRIORITY, 0, 0);
```

Producer threads call `k_fifo_put(&printk_fifo, mem_ptr)`; the consumer blocks in
`k_fifo_get(&printk_fifo, K_FOREVER)`. The FIFO node requires the first field of an item
to be a `void *fifo_reserved`, used internally by the kernel.

`samples/synchronization/src/main.c` shows both static and dynamic threads using two
semaphores to alternate work:

```c
K_SEM_DEFINE(thread_a_sem, 1, 1);   /* starts available */
K_SEM_DEFINE(thread_b_sem, 0, 1);   /* starts unavailable */

k_sem_take(my_sem, K_FOREVER);
/* ... work ... */
k_sem_give(other_sem);
```

Dynamic creation uses `K_THREAD_STACK_DEFINE`, `struct k_thread`, `k_thread_create()`,
`k_thread_name_set()` and `k_thread_start()`. The sample also shows SMP CPU pinning behind
`CONFIG_SMP && CONFIG_SCHED_CPU_MASK`.

### 8.5 Typical development loop

1. Choose a board and check its files under `boards/`.
2. Start from a sample; copy it and adapt `CMakeLists.txt`, `prj.conf`, `app.overlay`.
3. Enable features in `prj.conf` (use `west build -t menuconfig` to discover option names).
4. Describe new hardware in an overlay with a matching binding under `dts/bindings/`.
5. Build, flash and inspect logs; use `west debug` for breakpoints.
6. Add `sample.yaml`/`testcase.yaml` and run twister to protect the behavior.

Troubleshooting hints:

- Missing `CONFIG_*` macro: check fragment search order and regenerate with a pristine build.
- Device not available at runtime: call `device_is_ready()`; check the node's `status`
  property and whether the driver is enabled in Kconfig.
- Link-stage errors involving generated tables: inspect `CONFIG_USERSPACE`,
  `CONFIG_DEVICE_DEPS` and `CONFIG_GEN_ISR_TABLES` (they trigger extra linker passes).

---

## 9. Suggested Source Reading Roadmap

1. `samples/hello_world/CMakeLists.txt`, `prj.conf`, `src/main.c` — minimal application.
2. `samples/basic/blinky/src/main.c` — devicetree and driver usage.
3. `Kconfig.zephyr`, `cmake/modules/kconfig.cmake`, `cmake/modules/dts.cmake` — configuration pipeline.
4. `CMakeLists.txt` lines 44-92 — multi-stage linking model.
5. `include/zephyr/kernel.h` — API map (Doxygen groups for each service).
6. `kernel/init.c` — boot and init levels; `kernel/main_weak.c`, `kernel/idle.c`.
7. `kernel/sched.c` and `doc/kernel/services/scheduling/index.rst` — scheduling.
8. `kernel/thread.c`, `kernel/sem.c`, `kernel/msg_q.c`, `kernel/work.c` — thread and IPC patterns.
9. `kernel/timer.c`, `kernel/timeout.c` — time and timer handling.
10. `kernel/userspace.c`, `kernel/obj_core.c`, `arch/Kconfig` — syscall validation and isolation.
11. `include/zephyr/device.h`, `dts/bindings/gpio/`, a driver under `drivers/gpio/` — device model.
12. `subsys/CMakeLists.txt` and one subsystem (e.g. `subsys/net/`) — subsystem structure.
13. `scripts/twister`, `doc/develop/test/twister.rst` — testing infrastructure.
14. `west.yml` and `doc/build/sysbuild/` — workspace and multi-image builds.

---

## 10. Glossary

| Term | Meaning |
|---|---|
| west | Zephyr's multi-repository workspace and command tool (`west init`, `update`, `build`, `flash`, `debug`) |
| Kconfig | Compile-time feature selection system; produces `.config` and `autoconf.h` |
| Devicetree / overlay | Hardware description language; overlays customize board hardware per application |
| Binding | YAML schema that validates a devicetree node and generates macros |
| Thread | Kernel-scheduled execution context; cooperative or preemptive |
| Workqueue | Kernel thread that executes deferred work items |
| ISR | Interrupt service routine; runs outside thread context |
| Snippet | Named, composable set of Kconfig/DTS additions (`west build -S`) |
| Sysbuild | Build system for multiple images (application, bootloader, ...) |
| Twister | Test runner that builds and executes `testcase.yaml` / `sample.yaml` scenarios |
| HWMv2 | Hardware Model v2: SoC family/series/name based SoC selection in `soc/` |

---

## 11. Further Reading in This Repository

- `doc/introduction/index.rst` — features and scope.
- `doc/develop/getting_started/index.rst` — installation and first build.
- `doc/develop/west/build-flash-debug.rst` — west command reference.
- `doc/build/` — CMake package, Kconfig, devicetree, snippets, sysbuild.
- `doc/kernel/` — scheduling, threads, synchronization, data passing, memory, usermode.
- `doc/kernel/services/index.rst` — kernel service comparison tables.
- `doc/hardware/`, `doc/connectivity/`, `doc/services/`, `doc/security/` — subsystem guides.
- `CONTRIBUTING.rst` and `doc/contribute/` — contribution workflow and coding style.

---

## 12. Architect's Perspective: Verified Design Boundaries

This section records what a system architect can assert about this version after tracing the
source, and where its extension points are.

### 12.1 Layer boundaries and dependency direction

| Layer | Owns | May depend on | Extension point |
|---|---|---|---|
| Application | `src/`, `prj.conf`, overlays | Public APIs only | new app, `FILE_SUFFIX` variants |
| Public API | `include/zephyr/*.h` | kernel/driver types and ABI | new API header plus syscall metadata |
| Kernel / subsystems | `kernel/`, `subsys/` | device model, arch abstraction | `SYS_INIT()`, workqueues, frameworks |
| Drivers | `drivers/` | devicetree bindings, device model | new driver with `DT_DRV_COMPAT` |
| Hardware | `soc/`, `boards/`, `arch/` | nothing above | new board / SoC / architecture port |
| Modules | `modules/` via west | all three build inputs | `<module>/zephyr/module.yml` |

Dependencies point downward by design: drivers expose APIs that applications consume, and
`arch/` provides primitives the kernel builds on rather than layering on subsystems.
External code joins the build through
`cmake/modules/zephyr_module.cmake:8-29,51-70`: `scripts/zephyr_module.py` scans each west
project for `zephyr/module.yml` (or `zephyr/CMakeLists.txt`) and emits `Kconfig.modules`,
`zephyr_modules.txt`, their sysbuild counterparts and settings. This is the single extension
seam for third-party HALs and libraries.

### 12.2 Configuration precedence is an architectural contract

The ordering verified in Section 4 is not cosmetic: later sources override earlier ones.

- Kconfig: `prj.conf` → `socs/<qualifiers>.conf` → `boards/<board>.conf` → `EXTRA_CONF_FILE`.
  Setting `CONF_FILE` replaces automatic discovery.
- Devicetree: board DTS → `socs/` overlay → `boards/` overlay (including board revision)
  → `<BOARD>.overlay` / `app.overlay` → `EXTRA_DTC_OVERLAY_FILE`.
- Snippets: processed in the order given by repeated `-S`; later snippets win
  (`cmake/modules/snippets.cmake`).
- Generated outputs are authoritative: `<build>/.config`, `autoconf.h`, `zephyr.dts`,
  `devicetree_generated.h`. They are never edited by hand.

### 12.3 Generated artifacts and build graph invariants

Top-level `CMakeLists.txt:94-102` names generation targets that must complete before
`zephyr_interface` is usable (`CMakeLists.txt:1034-1039`):

| Target | Generated artifact |
|---|---|
| `syscall_list_h_target` | syscall list header for `z_impl_*` / `z_vrfy_*` dispatch |
| `driver_validation_h_target` | driver API validation header |
| `kobj_types_h_target` | kernel object type metadata for userspace |
| `device_api_ld_target` | linker sections for device API structures |
| `offsets_h` | structure offsets (retained for backward compatibility) |

These explain the multi-pass link: generated tables depend on final section addresses, so
`zephyr_pre0` (mutable layout) → `zephyr_pre1` (fixed layout) → `zephyr_final`.

### 12.4 Initialization ordering and device dependencies

Two distinct orders were verified in `include/zephyr/init.h` and `include/zephyr/device.h`:

- `SYS_INIT()` levels: `EARLY`, `PRE_KERNEL_1`, `PRE_KERNEL_2`, `POST_KERNEL`,
  `APPLICATION`, `SMP`, each with a priority inside its level.
- Device init levels: only `PRE_KERNEL_1`, `PRE_KERNEL_2`, `POST_KERNEL`.

`CONFIG_DEVICE_DEPS` enables generation of device dependency structures so that a driver
using a phandle from devicetree initializes after its provider. This is a build-time
guarantee, not a runtime best-effort.

### 12.5 Isolation and trust boundaries

- Without userspace, application and kernel share one address space (monolithic image).
- With `CONFIG_USERSPACE`, each syscall crosses a validated boundary: paired `z_impl_<api>`
  and `z_vrfy_<api>` functions, kernel-object permission tracking (`kernel/obj_core.c`) and
  memory domains (`kernel/mem_domain.c`), backed by MPU/MMU code in `arch/`.
- For higher assurance, TF-M/PSA runs separately: `west.yml` pins `trusted-firmware-m`,
  `tf-m-tests` and `psa-arch-tests`; `samples/tfm_integration/` contains non-secure samples;
  sysbuild composes secure/non-secure images into one flash/debug view.
- Zero-latency IRQs (`CONFIG_ZERO_LATENCY_IRQS`) deliberately sit outside the normal kernel
  masking boundary and therefore must not call regular kernel APIs.

### 12.6 Hardware-model abstraction

HWMv2 (`soc/CMakeLists.txt`, `soc/Kconfig.v2`) resolves `SOC_FAMILY` / `SOC_SERIES` /
`SOC_NAME`; board selection adds revision and qualifier overlays. A driver remains portable
because it never names a board: it matches a `compatible` from a YAML binding, iterates
instances with `DT_INST_FOREACH_STATUS_OKAY()`, and instantiates devices with
`DEVICE_DT_INST_DEFINE()`. Porting to a new board is normally a data/configuration task,
not a driver rewrite.

### 12.7 Architect verification checklist

- [ ] Can every dependency in the design be expressed as downward (app → API → kernel/subsys → driver → hardware)?
- [ ] Is each configurable behavior represented by a Kconfig option with a clear default?
- [ ] Are hardware differences expressed in devicetree rather than `#ifdef` in driver logic?
- [ ] Are init dependencies declared (device dependencies) rather than assumed?
- [ ] Is the trust boundary explicit (monolithic vs userspace vs TF-M)?
- [ ] Are generated files treated strictly as build products?
- [ ] Does the selected board/toolchain provide the primitives the configuration assumes (MPU, SMP IPI, tickless timer)?

---

## 13. Developer's Perspective: Verified Usage and Pitfalls

### 13.1 The actual west command surface

`scripts/west-commands.yml` registers these commands in this version: `completion`, `boards`,
`shields`, `build`, `twister`, `sign`, `flash`, `debug`, `debugserver`, `attach`, `rtt`,
`reset`, `zephyr-export`, `spdx`, `blobs`, `bindesc`, `robot`, `simulate`, `sdk`, `packages`,
`patch`, `gtags`. Useful discovery commands:

```sh
west boards                       # list supported boards
west shields                      # list supported shields
west build -t usage               # list build-system targets for the current build
west build -T tests/kernel/...    # build using a scenario from testcase.yaml
```

`-T/--test-item` is defined in `scripts/west_commands/build.py:135-141`.

### 13.2 Inspect what the build actually generated

When a configuration appears to have no effect, inspect these files instead of guessing:

| File | Purpose |
|---|---|
| `<build>/.config` | final Kconfig values after fragment merging |
| `<build>/zephyr/include/generated/zephyr/autoconf.h` | `CONFIG_*` macros seen by C |
| `<build>/zephyr/zephyr.dts` | fully resolved devicetree after overlays |
| `<build>/zephyr/include/generated/zephyr/devicetree_generated.h` | generated `DT_*` macros |
| `<build>/build.ninja`, `<build>/CMakeCache.txt` | effective CMake variables and targets |

Use `west build -t menuconfig` (or `west build -t guiconfig`) to change options
interactively; manual edits to `zephyr/.config` can be overwritten when dependencies are not
satisfied (`doc/build/kconfig/menuconfig.rst`).

### 13.3 API naming corrections verified in this pass

- Events use `k_event_wait()` / `k_event_wait_all()` (plus `_safe` variants); there is no
  `k_event_wait_set()` in this tree. `k_event_set()` *sets* event bits
  (`include/zephyr/kernel.h:2689-2857`).
- Device readiness is `device_is_ready(dev)` for a generic device and
  `gpio_is_ready_dt(spec)` for a GPIO spec produced from devicetree.
- Static threads start immediately with `K_THREAD_DEFINE()`; dynamic threads made with
  `k_thread_create()` need an explicit `k_thread_start()` unless a launch delay was given.

### 13.4 Common pitfalls

1. `DT_ALIAS(led0)` fails to compile → the board has no `led0` alias; add one in an overlay
   or use `GPIO_DT_SPEC_GET_OR()`.
2. A GPIO device exists but `gpio_is_ready_dt()` returns false → `CONFIG_GPIO=y` is missing,
   the controller node has `status = "disabled"`, or its driver is not enabled.
3. A Kconfig value keeps reverting → it was set in a lower-precedence fragment; use
   `EXTRA_CONF_FILE` (or `-D<OPTION>=y`) and rebuild pristine.
4. An overlay change has no effect → check the search/stop rule in Section 4.5 and whether
   `EXTRA_DTC_OVERLAY_FILE` is overriding it.
5. A thread stack overflows → increase the stack in `K_THREAD_STACK_DEFINE` /
   `K_THREAD_DEFINE`; enable stack checks when the platform supports them.
6. IPC from an ISR fails or hangs → only ISR-safe APIs are allowed (e.g. `k_sem_give`,
   `k_fifo_put`); consult the ISR column of `doc/kernel/services/index.rst`.
7. Spurious syscall faults with `CONFIG_USERSPACE=y` → the object was not granted to the
   calling thread, or the memory lies outside its memory domain.
8. Twister selects the wrong scenario → `-s` expects a scenario identifier, not a file name
   (Section 4.7).

### 13.5 Small configuration recipes

```conf
# Logging with a console-friendly default level
CONFIG_LOG=y
CONFIG_LOG_DEFAULT_LEVEL=3

# Interactive shell
CONFIG_SHELL=y

# Tickless kernel (board must be TICKLESS_CAPABLE)
CONFIG_TICKLESS_KERNEL=y
CONFIG_SYS_CLOCK_TICKS_PER_SEC=10000
```

These options come from `subsys/logging/`, `subsys/shell/` and `kernel/Kconfig` respectively;
confirm they are available for the chosen board with `west build -t menuconfig`.

### 13.6 Developer verification checklist

- [ ] The application builds for two targets (one real board plus an emulator or native_sim).
- [ ] `prj.conf` contains only options the application actually needs.
- [ ] Every device pointer is checked with `device_is_ready()` before first use.
- [ ] Every blocking call has a deliberate timeout or a justified `K_FOREVER`.
- [ ] New devicetree nodes have a matching binding and `status = "okay"`.
- [ ] `west build -t menuconfig` values match what appears in `.config` / `autoconf.h`.
- [ ] A `sample.yaml` or `testcase.yaml` exists and passes under twister.
