# FreeRTOS Kernel Architecture Guide

**Audience:** embedded software engineers, system architects, platform maintainers  
**Source baseline:** FreeRTOS-Kernel V11.3.1 in this workspace  
**Companion document:** `docs/FreeRTOS_Application_Guide.md`  
**Document type:** source-grounded architecture reference

---

## 1. Executive summary

FreeRTOS is a small, portable, priority-based real-time kernel. Its architecture separates a hardware-independent kernel core from a hardware- and compiler-specific port layer. Most of the kernel is implemented in three common C files: `tasks.c`, `queue.c`, and `list.c`. Optional services such as software timers, event groups, stream buffers, message buffers, and co-routines are compiled in only when explicitly enabled.

From an architect's perspective, FreeRTOS is best understood as a set of cooperating layers:

1. **Application layer** — tasks, ISRs, callbacks, and application-owned state.
2. **Kernel API layer** — task, queue, semaphore, mutex, timer, event, and buffer interfaces.
3. **Kernel core layer** — scheduler, task state management, IPC objects, memory allocation, and time management.
4. **Port layer** — context switching, interrupt masking, tick timer, and startup code.
5. **Hardware layer** — MCU/MPU, NVIC or equivalent interrupt controller, timer, and memory system.

The kernel is not a monolithic RTOS. It is a configurable library: `FreeRTOSConfig.h`, `configUSE_*` flags, `INCLUDE_*` switches, and the selected `FREERTOS_PORT` and `FREERTOS_HEAP` determine the exact code and data structures present in the final image.

---

## 2. Scope, version baseline, and repository layout

### 2.1 Version baseline

The kernel source in this workspace identifies itself as **V11.3.1**:

- `FreeRTOS/FreeRTOS-Kernel/include/task.h:57-60` defines `tskKERNEL_VERSION_NUMBER "V11.3.1"`.
- `FreeRTOS/FreeRTOS-Kernel/manifest.yml:1-4` declares the same version and the MIT license.
- Source file headers also carry the V11.3.1 label.

The top-level `README.md:8-26` describes the 202604-LTS release train and lists the pinned kernel as 11.3.0. This is a release-matrix statement, not the version string compiled into the kernel source tree. Treat the source headers as authoritative when documenting or debugging this exact checkout, and record both facts in configuration-management records.

### 2.2 Repository structure

| Path | Responsibility |
|---|---|
| `FreeRTOS/FreeRTOS-Kernel/tasks.c` | Task control block, scheduler, ready/delayed/suspended lists, tick handling, idle task |
| `FreeRTOS/FreeRTOS-Kernel/queue.c` | Queue implementation and the common object structure reused by semaphores and mutexes |
| `FreeRTOS/FreeRTOS-Kernel/list.c`, `include/list.h` | Intrusive linked lists used throughout the kernel |
| `FreeRTOS/FreeRTOS-Kernel/include/` | Public kernel headers and configuration contracts |
| `FreeRTOS/FreeRTOS-Kernel/portable/` | Compiler/CPU-specific ports and heap implementations |
| `FreeRTOS/FreeRTOS-Kernel/examples/template_configuration/` | Reference `FreeRTOSConfig.h` |
| `FreeRTOS/FreeRTOS-Kernel/examples/cmake_example/` | Minimal CMake project |
| `FreeRTOS/FreeRTOS-Plus-TCP/`, `coreMQTT/`, `coreHTTP/`, `coreJSON/`, `coreSNTP/`, `corePKCS11/`, `FreeRTOS-Cellular-Interface/`, `backoffAlgorithm/` | Bundled connectivity and IoT libraries; they are not part of the kernel core |
| `aws/` | Additional AWS IoT libraries in the LTS distribution |

The kernel README explicitly states that the common kernel is contained in `list.c`, `queue.c`, and `tasks.c`; `croutine.c` implements optional co-routines for severely memory-constrained systems (`FreeRTOS-Kernel/README.md:121-134`).

---

## 3. Architectural views

### 3.1 Logical view

```mermaid
flowchart TB
    APP[Application code<br/>tasks, ISRs, callbacks] --> API[Kernel API<br/>task.h, queue.h, semphr.h,<br/>timers.h, event_groups.h,<br/>stream_buffer.h, message_buffer.h]
    API --> CORE[Kernel core<br/>tasks.c, queue.c, list.c]
    API --> OPT[Optional services<br/>timers.c, event_groups.c,<br/>stream_buffer.c, croutine.c]
    OPT --> CORE
    CORE --> MEM[Heap implementations<br/>heap_1.c ... heap_5.c<br/>or static application memory]
    CORE --> PORT[Port layer<br/>portmacro.h, port.c, startup code]
    PORT --> HW[MCU / MPU / interrupt controller / timer]
    MEM --> HW
```

### 3.2 Physical build view

The supported CMake flow uses:

- a `freertos_config` interface target that exposes the directory containing `FreeRTOSConfig.h`;
- `FREERTOS_PORT` to select the compiler/CPU port;
- `FREERTOS_HEAP` to select heap implementations `1` through `5`, a custom implementation, or no heap for a static-only build.

If no heap implementation is selected, CMake adds none, which supports a fully static configuration (`FreeRTOS-Kernel/CMakeLists.txt:1-16`). The README shows the recommended `FetchContent` and `freertos_config` pattern (`FreeRTOS-Kernel/README.md:39-105`).

A simplified integration looks like this:

```cmake
add_library(freertos_config INTERFACE)
target_include_directories(freertos_config SYSTEM INTERFACE include)

set(FREERTOS_HEAP "4" CACHE STRING "" FORCE)
set(FREERTOS_PORT "GCC_ARM_CM4F" CACHE STRING "" FORCE)

add_subdirectory(path/to/FreeRTOS-Kernel)
target_link_libraries(app PRIVATE freertos_kernel)
```

The port matrix is large; the CMake file lists dozens of compiler/target combinations, including ARM Cortex-M, Cortex-A, RISC-V, Xtensa, MPU, secure/non-secure, and TF-M variants (`FreeRTOS-Kernel/CMakeLists.txt:42-130+`).

### 3.3 Runtime view

```mermaid
sequenceDiagram
    participant M as main()
    participant K as Kernel
    participant P as Port
    participant T as Task

    M->>K: xTaskCreate / xTaskCreateStatic
    K->>K: allocate or accept TCB + stack
    K->>K: insert task into ready list
    M->>K: vTaskStartScheduler()
    K->>K: create Idle task(s)
    K->>K: create Timer daemon if enabled
    K->>P: xPortStartScheduler()
    P->>T: restore first task context
    loop runtime
        T->>K: block, yield, or wait on an object
        K->>K: move T to delayed/event list
        K->>T: switch to highest-priority ready task
        P->>K: tick / interrupt
        K->>K: unblock expired tasks and check preemption
    end
```

---

## 4. Core design principles

| Principle | Implementation | Architectural consequence |
|---|---|---|
| Small trusted core | `list.c`, `queue.c`, `tasks.c` contain the primary kernel mechanisms | Easier review, certification, and debugging |
| Portability | `portmacro.h` contracts isolate architecture-specific behavior | One kernel core can serve many compilers and MCUs |
| Compile-time scalability | `configUSE_*` and `INCLUDE_*` flags remove unused code and fields | RAM/ROM footprint tracks the actual feature set |
| Deterministic scheduling | Fixed-priority preemptive scheduler with optional round-robin time slicing | Suitable for hard and soft real-time partitioning |
| Explicit memory ownership | Static and dynamic allocation APIs, five heap strategies | Product owners choose determinism versus convenience |
| ISR-aware API boundary | `...FromISR` functions and `portYIELD_FROM_ISR()` | Interrupt latency is bounded without blocking in ISRs |
| Object reuse | `Queue_t` represents queues, semaphores, and mutexes | Less duplicated code and state machinery |
| Optional isolation | MPU wrappers, privileged/unprivileged tasks, TrustZone-aware ports | Security and safety boundaries can be introduced incrementally |

---

## 5. Task and scheduler architecture

### 5.1 Task control block

Each task is represented by a TCB (`tskTCB`) defined in `FreeRTOS/FreeRTOS-Kernel/tasks.c:377-459`. The first field is always `pxTopOfStack`, and the optional MPU settings field is deliberately second; both constraints support debugger and port assumptions.

Important TCB fields include:

- `xStateListItem` and `xEventListItem` — intrusive list nodes;
- `uxPriority` — current priority, with zero as the lowest priority;
- `pxStack` and optionally `pxEndOfStack` — stack bounds;
- `uxBasePriority` and `uxMutexesHeld` — priority-inheritance state;
- `ulNotifiedValue[]` and `ucNotifyState[]` — direct-to-task notifications;
- `uxCoreAffinityMask`, `xTaskRunState`, and `uxTaskAttributes` — SMP support;
- optional TLS, run-time statistics, POSIX errno, and tracing fields.

Because many fields are conditionally compiled, the TCB size is configuration-dependent.

### 5.2 Scheduler state

The scheduler tracks tasks using intrusive lists (`tasks.c:474-496`):

- `pxReadyTasksLists[configMAX_PRIORITIES]` — ready tasks grouped by priority;
- `xDelayedTaskList1` and `xDelayedTaskList2` — blocked-with-timeout tasks, swapped at tick wrap-around;
- `xPendingReadyList` — tasks made ready while the scheduler was suspended;
- `xSuspendedTaskList` — explicitly suspended tasks;
- `xTasksWaitingTermination` — deleted tasks whose TCB/stack have not yet been reclaimed.

Task states exposed by `eTaskGetState()` are `eRunning`, `eReady`, `eBlocked`, `eSuspended`, `eDeleted`, and `eInvalid` (`include/task.h:108-117`).

```mermaid
stateDiagram-v2
    [*] --> Ready: xTaskCreate / xTaskCreateStatic
    Ready --> Running: scheduler selects task
    Running --> Ready: preemption, yield, time slice
    Running --> Blocked: queue wait, semaphore take, delay, notification wait
    Blocked --> Ready: event, timeout, notification
    Running --> Suspended: vTaskSuspend
    Blocked --> Suspended: vTaskSuspend
    Suspended --> Ready: vTaskResume
    Running --> Deleted: vTaskDelete
    Deleted --> [*]: Idle task frees memory
```

### 5.3 Startup sequence

`vTaskStartScheduler()` (`tasks.c:3742-3844`) performs the following steps:

1. Validate SMP affinity constraints if applicable.
2. Create one Idle task per core via `prvCreateIdleTasks()`.
3. Create the timer daemon task when `configUSE_TIMERS == 1`.
4. Call `freertos_tasks_c_additions_init()` when `FREERTOS_TASKS_C_ADDITIONS_INIT` is defined.
5. Disable interrupts so no tick occurs before `xPortStartScheduler()`.
6. Set `xNextTaskUnblockTime`, `xSchedulerRunning`, and `xTickCount`.
7. Configure run-time statistics and trace hooks.
8. Call `xPortStartScheduler()`, which normally does not return.

If creation of the Idle or timer task fails, `vTaskStartScheduler()` asserts before calling `xPortStartScheduler()` (`tasks.c:3827-3833`). Most ports do not return from `xPortStartScheduler()`; if one does, the kernel falls through to the end of the function. In most embedded ports there is no meaningful code after `vTaskStartScheduler()`.

### 5.4 Scheduling policy

The scheduler selects the highest-priority ready task. Configuration controls the following behavior:

| Option | Effect |
|---|---|
| `configUSE_PREEMPTION == 1` | A higher-priority task that becomes ready preempts the current task |
| `configUSE_PREEMPTION == 0` | Cooperative scheduling; a task runs until it blocks or yields |
| `configUSE_TIME_SLICING == 1` | Equal-priority ready tasks rotate on each tick |
| `configIDLE_SHOULD_YIELD == 1` | Idle yields to application tasks at priority 0 |
| `configUSE_PORT_OPTIMISED_TASK_SELECTION == 1` | Uses a port-specific highest-priority selection instruction instead of a generic scan |
| `configMAX_PRIORITIES` | Defines the number of priority levels; valid range is `0 .. configMAX_PRIORITIES - 1` |

The tick handler `xTaskIncrementTick()` moves expired tasks from delayed lists to the ready lists and may request a context switch. Two delayed lists avoid sorting problems when `TickType_t` wraps.

### 5.5 Multicore extension

V11.3.1 includes SMP support under `configNUMBER_OF_CORES`. Key mechanisms are:

- `pxCurrentTCBs[configNUMBER_OF_CORES]` instead of a single current TCB;
- one Idle task per core, with passive Idle behavior on secondary cores;
- per-core pending-yield state;
- core affinity via `vTaskCoreAffinitySet()` / `vTaskCoreAffinityGet()` when enabled;
- `configRUN_MULTIPLE_PRIORITIES` to decide whether lower-priority tasks may run concurrently with higher-priority ones;
- SMP-specific port macros for interrupt masking and cross-core arbitration.

SMP support is a port/configuration contract, not a guarantee that every board supports every topology. Architects should select a port explicitly and validate its SMP documentation.

### 5.6 Co-routines

`croutine.c` implements optional co-routines for very small systems. They share a single stack and are scheduled cooperatively through `vCoRoutineSchedule()`. They are excluded by default and are not a substitute for preemptive tasks in new, memory-rich designs.

---

## 6. Kernel object architecture

### 6.1 The unified `Queue_t`

`queue.c:103-140` defines `Queue_t`, the kernel's common object structure. It contains:

- storage pointers `pcHead` and `pcWriteTo`;
- a union that is either queue pointers or semaphore/mutex data;
- priority-ordered `xTasksWaitingToSend` and `xTasksWaitingToReceive` lists;
- `uxMessagesWaiting`, `uxLength`, and `uxItemSize`;
- `cRxLock` and `cTxLock` for deferred list operations.

For mutexes, `pcHead == NULL` repurposes the object so the union can hold `xMutexHolder` and `uxRecursiveCallCount` (`queue.c:56-83`). This is a deliberate memory-saving design decision.

Queues copy items by value, not by reference (`queue.c:98-102`). This simplifies lifetime management but makes large payloads expensive; passing pointers to application-owned buffers is usually preferable.

### 6.2 IPC primitive map

| Primitive | Underlying mechanism | Key property | ISR-safe path |
|---|---|---|---|
| Queue | `Queue_t` with item storage | FIFO/LIFO, by-value copy, blocking send/receive | `xQueueSendFromISR()`, `xQueueReceiveFromISR()` |
| Binary semaphore | Queue with zero-length items | Signal/event; initially empty | `xSemaphoreGiveFromISR()` |
| Counting semaphore | Queue counter style | Resource counting | `xSemaphoreGiveFromISR()` |
| Mutex | Special `Queue_t` variant | Ownership and priority inheritance | No; never use a mutex in an ISR |
| Recursive mutex | Mutex with recursive count | Same owner may take repeatedly | No |
| Direct task notification | Fields inside the TCB | Lightweight signal/count/value; no separate object | `xTaskNotifyFromISR()`, `vTaskNotifyGiveFromISR()` |
| Event group | Bit word plus waiter list | Multi-bit state and rendezvous | `xEventGroupSetBitsFromISR()` via daemon task; requires `INCLUDE_xTimerPendFunctionCall == 1` and `configUSE_TIMERS == 1` |
| Stream buffer | Byte-stream ring buffer | Continuous byte stream | `xStreamBufferSendFromISR()`, `xStreamBufferReceiveFromISR()` |
| Message buffer | Stream buffer with length prefixes | Discrete variable-length messages | `xMessageBufferSendFromISR()`, `xMessageBufferReceiveFromISR()` |
| Queue set | Wrapper over multiple queues/semaphores | Wait on any member | `xQueueSelectFromSetFromISR()` |

### 6.3 Priority inheritance

A mutex stores its owner and tracks how many mutexes a task holds (`tasks.c:416-419`). When a higher-priority task blocks on a mutex held by a lower-priority task, `xTaskPriorityInherit()` temporarily raises the holder's priority. On release, `xTaskPriorityDisinherit()` restores the base priority. Timeout paths use `vTaskPriorityDisinheritAfterTimeout()` to account for remaining waiters.

Binary and counting semaphores do not provide priority inheritance; use a mutex for short critical regions that need inversion control.

### 6.4 Direct task notifications

Task notifications are stored in the TCB rather than in a standalone kernel object (`tasks.c:437-440`). Supported actions are:

- `eNoAction`
- `eSetBits`
- `eIncrement`
- `eSetValueWithOverwrite`
- `eSetValueWithoutOverwrite`

`configTASK_NOTIFICATION_ARRAY_ENTRIES` controls how many notification slots each task has. APIs without an `Indexed` suffix operate on index 0 for backward compatibility (`include/task.h:81-86`). Notifications are typically smaller and faster than queues or semaphores, but only the target task can wait on them.

### 6.5 Event groups

An event group contains `uxEventBits` and a list of tasks waiting for bit patterns (`event_groups.c:55-57`). Tasks can wait for any or all bits. `xEventGroupSync()` supports rendezvous between multiple tasks.

The number of usable bits depends on tick width: 8 bits for 16-bit ticks, 24 bits for 32-bit ticks, and 56 bits for 64-bit ticks. This follows from the control-bit masks (`include/event_groups.h:42-57`) and the definition of `EventBits_t` as `TickType_t` (`include/event_groups.h:105-113`). Because setting bits from an ISR may unblock tasks, `xEventGroupSetBitsFromISR()` defers work to the timer daemon. It is compiled only when both `INCLUDE_xTimerPendFunctionCall` and `configUSE_TIMERS` are `1`, and it must not be called from a critical section (`event_groups.c:815-833`).

### 6.6 Stream and message buffers

Stream buffers are designed for one writer and one reader. The header explicitly requires application-side serialization for multiple writers or readers (`include/stream_buffer.h:35-48`). A message buffer is a stream buffer with a length prefix of type `configMESSAGE_BUFFER_LENGTH_TYPE` for each message; the type defaults to `size_t` but can be narrowed (`include/message_buffer.h:30-60`, `include/FreeRTOS.h:2884-2890`), so every message has framing overhead.

Unlike queues, stream and message buffers use task notifications to wake waiters rather than maintaining dedicated blocking lists in the buffer object.

---

## 7. Memory architecture

### 7.1 Static and dynamic allocation

The kernel supports three allocation combinations:

1. **Static only** — `configSUPPORT_STATIC_ALLOCATION = 1` and `configSUPPORT_DYNAMIC_ALLOCATION = 0`; objects are created with `x...CreateStatic()` APIs.
2. **Dynamic only** — `configSUPPORT_DYNAMIC_ALLOCATION = 1` and `configSUPPORT_STATIC_ALLOCATION = 0`; objects use `pvPortMalloc()`.
3. **Mixed** — both flags are `1`; each object records whether its memory must be freed.

The backward-compatible defaults are static allocation disabled and dynamic allocation enabled (`include/FreeRTOS.h:2841-2853`). Static allocation gives deterministic memory use and can remove the heap entirely; dynamic allocation improves flexibility but requires heap sizing and failure handling.

### 7.2 Heap implementations

| Heap | Behavior | Typical use |
|---|---|---|
| `heap_1.c` | Linear bump allocation, no free | Boot-time-only allocations; simplest and most deterministic |
| `heap_2.c` | Free supported, no coalescing | Legacy use where object sizes are uniform; fragmentation risk |
| `heap_3.c` | Wraps compiler `malloc()`/`free()` with scheduler suspension | When a toolchain heap is already configured |
| `heap_4.c` | Address-ordered free list with coalescing | General-purpose dynamic allocation |
| `heap_5.c` | `heap_4` behavior across multiple non-contiguous regions | MCUs with fragmented or multiple SRAM banks |

`heap_5.c` requires `vPortDefineHeapRegions()` before any allocation, and regions must be supplied in ascending address order and terminated by a `{ NULL, 0 }` entry (`portable/MemMang/heap_5.c:29-70`).

Additional mechanisms include:

- `configHEAP_CLEAR_MEMORY_ON_FREE` for clearing freed memory;
- `configENABLE_HEAP_PROTECTOR` for boundary checking and pointer obfuscation in `heap_4`/`heap_5`;
- `vApplicationMallocFailedHook()` via `configUSE_MALLOC_FAILED_HOOK`;
- `xPortGetFreeHeapSize()` and `xPortGetMinimumEverFreeHeapSize()` for monitoring.

### 7.3 Stacks

Stack depth parameters are expressed in `StackType_t` words, not bytes. Idle and timer tasks can use application-provided memory through `vApplicationGetIdleTaskMemory()` and `vApplicationGetTimerTaskMemory()` when static allocation is selected.

Stack overflow detection is controlled by `configCHECK_FOR_STACK_OVERFLOW`. Mode 1 is a cheap check; mode 2 fills new stacks with a known fill byte at task creation (`tasks.c:119-121`, `1833-1836`) and checks for that pattern later. It detects most overflows but is not exhaustive.

---

## 8. Time, timers, and power management

### 8.1 Tick time

The kernel tick rate is `configTICK_RATE_HZ`; the default template value is 100 Hz. `pdMS_TO_TICKS()` converts milliseconds to ticks at the configured resolution. Tick width can be 16, 32, or 64 bits through `configTICK_TYPE_WIDTH_IN_BITS` / `configUSE_16_BIT_TICKS`.

A tick is both a timekeeping event and a scheduling event. High tick rates improve resolution but increase interrupt overhead.

### 8.2 Software timers

Software timers are implemented by a timer daemon task, not by hardware timer interrupts. Commands are sent to the daemon through an internal queue (`timers.c:100-135`, `timers.c:237-329`). One-shot timers enter a dormant state after expiry; auto-reload timers repeat.

The daemon priority, stack size, and command queue length are configured by:

- `configTIMER_TASK_PRIORITY`
- `configTIMER_TASK_STACK_DEPTH`
- `configTIMER_QUEUE_LENGTH`

Timer callbacks must not call blocking timer APIs. A deadlock is possible if a callback blocks on the same daemon that is executing the callback.

### 8.3 Tickless idle

When `configUSE_TICKLESS_IDLE != 0`, the Idle task can suppress periodic ticks and ask the port to place the MCU into a low-power state. The flow is:

1. Estimate the expected idle period.
2. If it is at least `configEXPECTED_IDLE_TIME_BEFORE_SLEEP`, suspend the scheduler.
3. Re-check readiness and call `portSUPPRESS_TICKS_AND_SLEEP()`.
4. Compensate the tick count when the MCU wakes.

`eTaskConfirmSleepModeStatus()` allows the port to abort sleep or enter a deeper mode when no task has a timeout (`tasks.c:6045-6091`). Correct implementation is port-specific; clock accuracy and wake-up sources must be validated on real hardware.

---

## 9. Interrupt and port architecture

### 9.1 Port contract

A port defines the macros and functions used by the portable kernel core. Typical `portmacro.h` contracts include:

- `portSTACK_GROWTH`, `portBYTE_ALIGNMENT`, `portTICK_PERIOD_MS`;
- `portYIELD`, `portYIELD_FROM_ISR`;
- `portDISABLE_INTERRUPTS`, `portENABLE_INTERRUPTS`;
- `portSET_INTERRUPT_MASK_FROM_ISR`, `portCLEAR_INTERRUPT_MASK_FROM_ISR`;
- `portENTER_CRITICAL`, `portEXIT_CRITICAL`.

For Cortex-M ports, `BASEPRI` commonly masks interrupts at or below `configMAX_SYSCALL_INTERRUPT_PRIORITY`. Higher-priority interrupts are never masked by the kernel, so they must never call FreeRTOS APIs.

### 9.2 Context switching

The port provides the low-level switch mechanism. For example, the GCC ARM Cortex-M4F port installs SVC and PendSV handlers, supports the tick timer, asserts that the SVC and PendSV handlers are installed, configures the tick timer, and restores the first task context in `xPortStartScheduler()` (`portable/GCC/ARM_CM4F/port.c:305-464`). SysTick installation is intentionally not asserted because the tick may be driven by another timer (`port.c:329-343`); the first task starts at `port.c:451`.

The portable kernel requests a switch through `portYIELD_WITHIN_API()` or `vTaskYieldWithinAPI()`; ISRs request it through `portYIELD_FROM_ISR()` after calling a `...FromISR` API.

### 9.3 Interrupt classification

| Interrupt class | FreeRTOS API allowed | Design guidance |
|---|---|---|
| Above `configMAX_SYSCALL_INTERRUPT_PRIORITY` | No | Keep extremely short; communicate through lock-free hardware-level mechanisms or deferred non-ISR work |
| At or below kernel syscall priority | Only `...FromISR` APIs | Pass `pxHigherPriorityTaskWoken` and call `portYIELD_FROM_ISR()` before return |
| Task context | Normal APIs | May block, take mutexes, and wait on kernel objects |

`configCHECK_HANDLER_INSTALLATION` defaults to `1` and requires `configASSERT()` when enabled. It validates direct handler installation; applications using indirect vector routing must set it to `0` (`include/FreeRTOS.h:400-408`, `portable/GCC/ARM_CM4F/port.c:321-324`).

---

## 10. Concurrency, critical sections, and reentrancy

FreeRTOS does not provide a C-language memory model; correctness comes from using its synchronization primitives consistently.

### 10.1 Mutual exclusion mechanisms

| Mechanism | Scope | Behavior |
|---|---|---|
| `taskENTER_CRITICAL()` / `taskEXIT_CRITICAL()` | Short code regions | Disables interrupts or masks up to the kernel priority; must be very short |
| `taskENTER_CRITICAL_FROM_ISR()` / `taskEXIT_CRITICAL_FROM_ISR()` | ISR-safe short regions | Saves and restores the interrupt mask |
| `vTaskSuspendAll()` / `xTaskResumeAll()` | Longer task-only regions | Suspends scheduling without disabling interrupts; defers ready-list updates |
| Mutex | Shared resource ownership | Blocking, with priority inheritance |
| Queue locks | Internal queue/ISR optimization | Tracks operations while list updates are deferred |

SMP builds use additional port-level locks and critical-section helpers. Do not assume single-core behavior in SMP-enabled code.

### 10.2 Reentrancy rules

- Use only `...FromISR` APIs from interrupt context.
- Never block in an ISR or in Idle/Tick hook functions.
- Never call a mutex API from an ISR.
- Do not delete a queue or semaphore while a task is blocked on it.
- Protect shared hardware registers and application globals with the appropriate kernel primitive.
- Treat callbacks, including timer callbacks, as part of the calling execution context.

---

## 11. Security, isolation, and safety mechanisms

### 11.1 MPU and TrustZone

When `portUSING_MPU_WRAPPERS == 1`, the TCB carries MPU settings and API calls pass through wrapper/syscall layers (`tasks.c:381-383`, `portable/Common/mpu_wrappers*.c`, `include/mpu_wrappers.h`). Ports exist for MPU-enabled Cortex-M, secure/non-secure, and TF-M configurations.

These mechanisms are architecture-specific. The application must define memory regions and privileges; selecting an MPU port alone does not create a secure system.

### 11.2 Assertions and configuration validation

`configASSERT()` is empty by default unless the application defines it (`include/FreeRTOS.h:97-102`). The template configuration defines it to disable interrupts and enter an infinite loop, making failures visible to a debugger (`examples/template_configuration/FreeRTOSConfig.h:410-427`).

Kernel headers contain compile-time checks for mandatory options, tick width, stack depth type, priority configuration, and hook prerequisites. Enable assertions during development and keep a deliberate production policy.

### 11.3 Diagnostics

Available facilities include:

- stack overflow hooks;
- malloc-failed hook;
- idle and tick hooks;
- run-time statistics;
- trace facility and trace macros;
- queue registry for kernel-aware debuggers;
- stack high-water mark APIs;
- list integrity check bytes.

These facilities are independently configurable so production builds can retain only the diagnostics they need.

---

## 12. Configuration and scaling model

Configuration is centralized in `FreeRTOSConfig.h` and supplemented by the `INCLUDE_*` macros. `FreeRTOS.h:218-306` assigns default values of zero to many `INCLUDE_*` symbols, allowing unused API implementations to be removed.

Major configuration families are:

| Family | Examples |
|---|---|
| Scheduling | `configUSE_PREEMPTION`, `configUSE_TIME_SLICING`, `configMAX_PRIORITIES`, `configUSE_PORT_OPTIMISED_TASK_SELECTION` |
| Time | `configTICK_RATE_HZ`, `configCPU_CLOCK_HZ`, `configTICK_TYPE_WIDTH_IN_BITS` |
| IPC services | `configUSE_MUTEXES`, `configUSE_RECURSIVE_MUTEXES`, `configUSE_COUNTING_SEMAPHORES`, `configUSE_TASK_NOTIFICATIONS`, `configUSE_EVENT_GROUPS`, `configUSE_QUEUE_SETS`, `configUSE_STREAM_BUFFERS` |
| Memory | `configSUPPORT_STATIC_ALLOCATION`, `configSUPPORT_DYNAMIC_ALLOCATION`, `configTOTAL_HEAP_SIZE`, heap-specific options |
| Timers | `configUSE_TIMERS`, `configTIMER_TASK_PRIORITY`, `configTIMER_TASK_STACK_DEPTH`, `configTIMER_QUEUE_LENGTH` |
| Power | `configUSE_TICKLESS_IDLE`, `configEXPECTED_IDLE_TIME_BEFORE_SLEEP` |
| Diagnostics | `configASSERT`, `configCHECK_FOR_STACK_OVERFLOW`, `configUSE_TRACE_FACILITY`, `configGENERATE_RUN_TIME_STATS` |
| Multicore/isolation | `configNUMBER_OF_CORES`, `configUSE_CORE_AFFINITY`, MPU and TrustZone options |

Every added feature has a RAM, ROM, or execution-time cost. Architects should treat `FreeRTOSConfig.h` as a reviewed interface contract, not as an incidental header.

---

## 13. Architectural decisions and trade-offs

| Decision | Benefit | Cost / constraint | Guidance |
|---|---|---|---|
| Priority-based preemptive scheduler | Fast response to high-priority events | Poorly chosen priorities can starve lower-priority work | Assign priorities by deadline and criticality, not by code convenience |
| `Queue_t` reuse | Small code footprint | Structure union couples several object semantics | Use the documented API macros rather than accessing internals |
| Direct task notifications | Very low overhead | Single receiver; some actions overwrite values | Prefer for one-to-one signaling and lightweight counters |
| By-value queues | Simple ownership model | Copy cost for large messages | Queue pointers to immutable or reference-counted buffers |
| Tick-based timing | Portable and simple | Tick resolution limits timing granularity | Use `xTaskDelayUntil()` or `xTaskPeriodicDelay()` for periodic work |
| Timer daemon | No extra hardware timer needed | Callback latency depends on daemon priority | Give the daemon an appropriate priority and never block its callbacks |
| Compile-time feature removal | Minimal footprint | API availability varies by configuration | Validate the final configuration in CI |
| Static allocation | Deterministic memory | More application-managed buffers | Preferred for safety-critical and fixed-function products |
| Dynamic allocation | Flexibility | Fragmentation and allocation failure | Choose heap deliberately and monitor minimum free heap |
| SMP support | Parallel execution | More complex synchronization and affinity rules | Start single-core unless the workload justifies SMP |

---

## 14. Integration with the wider FreeRTOS LTS distribution

The kernel provides scheduling and IPC. The LTS repository also bundles networking, MQTT, HTTP, JSON, SNTP, PKCS#11, cellular, backoff, SigV4, Device Shadow, Device Defender, Jobs, Fleet Provisioning, and MQTT File Streams libraries. These libraries are application components built on top of the kernel; they introduce their own configuration, sockets, buffers, retries, and security requirements.

Recommended boundary:

- keep kernel configuration in `FreeRTOSConfig.h`;
- keep network/IoT library configuration in their own headers;
- isolate board drivers behind application-facing interfaces;
- use queues, stream buffers, or task notifications to cross boundaries;
- avoid calling high-level IoT APIs from ISRs or timer callbacks;
- define clear ownership for buffers passed between layers.

---

## 15. Source map

| Topic | Primary source |
|---|---|
| Version string | `FreeRTOS/FreeRTOS-Kernel/include/task.h:57-60` |
| Repository layout | `FreeRTOS/FreeRTOS-Kernel/README.md:121-134` |
| CMake integration | `FreeRTOS/FreeRTOS-Kernel/README.md:39-105`, `FreeRTOS/FreeRTOS-Kernel/CMakeLists.txt:1-16` |
| TCB and kernel lists | `FreeRTOS/FreeRTOS-Kernel/tasks.c:377-496` |
| Scheduler startup | `FreeRTOS/FreeRTOS-Kernel/tasks.c:3742-3844` |
| Task states | `FreeRTOS/FreeRTOS-Kernel/include/task.h:108-117` |
| Notification actions | `FreeRTOS/FreeRTOS-Kernel/include/task.h:119-127` |
| Queue object model | `FreeRTOS/FreeRTOS-Kernel/queue.c:56-140` |
| Mutex priority inheritance | `FreeRTOS/FreeRTOS-Kernel/tasks.c:6745-7055`, `FreeRTOS/FreeRTOS-Kernel/queue.c:1795`, `2413` |
| Event groups | `FreeRTOS/FreeRTOS-Kernel/event_groups.c:55-57`, `185-280`, `547-644`, `815-833` |
| Stream/message buffers | `FreeRTOS/FreeRTOS-Kernel/include/stream_buffer.h:35-48`, `include/message_buffer.h:30-60` |
| Heap strategies | `FreeRTOS/FreeRTOS-Kernel/portable/MemMang/heap_1.c` through `heap_5.c` |
| Timer daemon | `FreeRTOS/FreeRTOS-Kernel/timers.c:83-135`, `237-329` |
| Tickless idle | `FreeRTOS/FreeRTOS-Kernel/tasks.c:5908-6093` |
| Static kernel memory | `FreeRTOS/FreeRTOS-Kernel/tasks.c:8846-8908` |
| Port example | `FreeRTOS/FreeRTOS-Kernel/portable/GCC/ARM_CM4F/port.c:305-464` |
| Assertions and config validation | `FreeRTOS/FreeRTOS-Kernel/include/FreeRTOS.h:60-66`, `97-102`, `178-211`, `388-408` |
| API gating | `FreeRTOS/FreeRTOS-Kernel/include/FreeRTOS.h:218-306` |
| Configuration template | `FreeRTOS/FreeRTOS-Kernel/examples/template_configuration/FreeRTOSConfig.h` |
| Minimal example | `FreeRTOS/FreeRTOS-Kernel/examples/cmake_example/main.c:65-89` |

---

## 16. Glossary

| Term | Meaning |
|---|---|
| TCB | Task control block; kernel metadata for one task |
| Tick | Periodic time interrupt that drives delays and time slicing |
| Ready list | Kernel list of tasks eligible to run |
| Delayed list | Kernel list of tasks blocked until a tick count is reached |
| Deferred interrupt processing | Moving non-critical ISR work into a task |
| Priority inheritance | Temporarily raising a mutex owner's priority to reduce inversion |
| Tickless idle | Suppressing periodic ticks during long idle periods |
| Port | CPU/compiler-specific layer that adapts the kernel to hardware |
| Static allocation | Compile-time or application-provided object memory |
| SMP | Symmetric multiprocessing; more than one core running the kernel |
