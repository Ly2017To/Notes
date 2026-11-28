# FreeRTOS Application Development Guide

**Audience:** firmware engineers, application architects, integrators  
**Source baseline:** FreeRTOS-Kernel V11.3.1 in this workspace  
**Release note:** The top-level `README.md:8-26` lists 11.3.0 in the 202604-LTS matrix; this guide follows the source version string in `include/task.h:57-60`.  
**Companion document:** `docs/FreeRTOS_Architecture_Guide.md`  
**Document type:** practical API and design guide

---

## 1. Purpose and scope

This guide explains how to build applications on the FreeRTOS kernel in this repository. It covers task design, scheduling, inter-process communication, interrupts, memory, timers, power management, configuration, diagnostics, and common failure modes.

It is intentionally source-grounded: API behavior and constraints are taken from the kernel headers and implementation, including `include/task.h`, `include/queue.h`, `include/semphr.h`, `include/event_groups.h`, `include/stream_buffer.h`, `include/message_buffer.h`, `include/timers.h`, and `examples/template_configuration/FreeRTOSConfig.h`.

---

## 2. Quick-start checklist

Before writing application code, decide the following:

- **Port:** CPU, compiler, interrupt controller, and tick source.
- **Heap:** `heap_1` through `heap_5`, a custom allocator, or no heap.
- **Allocation policy:** static, dynamic, or mixed.
- **Tick rate:** `configTICK_RATE_HZ`; higher rates increase overhead.
- **Priority model:** task priorities by deadline and criticality.
- **IPC strategy:** queue, notification, mutex, semaphore, event group, or buffer.
- **ISR boundary:** which interrupts may call FreeRTOS APIs.
- **Diagnostics:** `configASSERT`, stack checking, hooks, trace facilities.
- **Power policy:** tickful or tickless idle.
- **Isolation:** MPU, TrustZone, or none.

Minimum production sanity checks:

1. `configASSERT()` is defined and active during development.
2. `configCHECK_FOR_STACK_OVERFLOW` is enabled and its hook is implemented.
3. Dynamic allocation failures are detected or allocation is strictly static.
4. Every `...FromISR` API that accepts `pxHigherPriorityTaskWoken` has its output handled.
5. Idle and timer tasks have adequate stack and memory.
6. Interrupt priorities satisfy `configMAX_SYSCALL_INTERRUPT_PRIORITY`.

---

## 3. Build integration

### 3.1 CMake integration

The kernel README recommends `FetchContent` or a git submodule, plus an `freertos_config` interface target that exposes `FreeRTOSConfig.h`.

```cmake
add_library(freertos_config INTERFACE)
target_include_directories(freertos_config SYSTEM INTERFACE include)
target_compile_definitions(freertos_config INTERFACE projCOVERAGE_TEST=0)

set(FREERTOS_HEAP "4" CACHE STRING "" FORCE)
set(FREERTOS_PORT "GCC_ARM_CM4F" CACHE STRING "" FORCE)

add_subdirectory(path/to/FreeRTOS-Kernel)
target_link_libraries(firmware PRIVATE freertos_kernel)
```

If `FREERTOS_HEAP` is omitted, CMake adds no heap implementation (`FreeRTOS-Kernel/CMakeLists.txt:12-16`, `271-277`). A valid static-only build also sets `configSUPPORT_DYNAMIC_ALLOCATION == 0` and provides Idle/Timer task memory through `configKERNEL_PROVIDED_STATIC_MEMORY == 1` or application implementations of `vApplicationGetIdleTaskMemory()` and `vApplicationGetTimerTaskMemory()` (`tasks.c:8846-8908`). Omitting the heap source while dynamic allocation remains enabled leaves `pvPortMalloc()`/`vPortFree()` undefined, causing a link error unless the application supplies its own allocator.

### 3.2 Required source files

A typical project includes:

- `tasks.c`
- `queue.c`
- `list.c`
- one port directory
- one heap implementation if dynamic allocation is used
- the kernel source files below; CMake adds them to `freertos_kernel`, and configuration macros compile out unused code:

| Service | Source file | Configuration |
|---|---|---|
| Software timers | `timers.c` | `configUSE_TIMERS` |
| Event groups | `event_groups.c` | `configUSE_EVENT_GROUPS` |
| Stream buffers | `stream_buffer.c` | `configUSE_STREAM_BUFFERS` |
| Message buffers | `stream_buffer.c` | `configUSE_STREAM_BUFFERS` |
| Co-routines | `croutine.c` | `configUSE_CO_ROUTINES` |

---

## 4. Minimal application

The following pattern is based on `FreeRTOS-Kernel/examples/cmake_example/main.c:65-89` and uses a statically allocated application task. It does not by itself make the whole image heap-free; the static Build prerequisites in Section 3.1 must also be satisfied.

```c
#include <FreeRTOS.h>
#include <task.h>

#define SENSOR_STACK_WORDS    ( 256U )

static StackType_t sensorStack[ SENSOR_STACK_WORDS ];
static StaticTask_t sensorTCB;

static void sensorTask( void * parameters )
{
    ( void ) parameters;

    for( ; ; )
    {
        /* Application work. */
        vTaskDelay( pdMS_TO_TICKS( 100U ) );
    }
}

int main( void )
{
    ( void ) xTaskCreateStatic( sensorTask,
                                "sensor",
                                SENSOR_STACK_WORDS,
                                NULL,
                                2U,
                                sensorStack,
                                &sensorTCB );

    vTaskStartScheduler();

    /* Normally unreachable. */
    for( ; ; )
    {
    }
}
```

A dynamic variant uses `xTaskCreate()` and requires a configured heap:

```c
BaseType_t status = xTaskCreate( sensorTask,
                                 "sensor",
                                 256U,
                                 NULL,
                                 2U,
                                 NULL );

configASSERT( status == pdPASS );
```

Always check dynamic creation results. `xTaskCreate()` returns `pdPASS` on success and otherwise an error code such as `errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY` through a `BaseType_t` result (`include/task.h:358-359`, `395-401`); other dynamic create APIs return a handle that is `NULL` on failure.

---

## 5. Task design

### 5.1 Task lifecycle

A task is usually created before the scheduler starts, then enters the Ready state. It runs when selected by the scheduler and may move to Blocked, Suspended, or Deleted states.

Relevant APIs:

| Operation | API |
|---|---|
| Create, dynamic | `xTaskCreate()` |
| Create, static | `xTaskCreateStatic()` |
| Delete | `vTaskDelete()` |
| Delay | `vTaskDelay()` |
| Absolute periodic delay | `xTaskDelayUntil()` |
| Periodic delay with catch-up count | `xTaskPeriodicDelay()` (requires `INCLUDE_xTaskDelayUntil == 1`) |
| Change priority | `vTaskPrioritySet()` |
| Suspend / resume | `vTaskSuspend()`, `vTaskResume()` |
| Query state | `eTaskGetState()` |
| Stack high-water mark | `uxTaskGetStackHighWaterMark()` |

`vTaskDelete(NULL)` deletes the calling task. For dynamically allocated tasks, the Idle task reclaims the TCB and stack after the task stops running. Static task memory is not reclaimed by the kernel.

### 5.2 Priority assignment

FreeRTOS priorities range from `0` to `configMAX_PRIORITIES - 1`; `0` is the lowest and is used by the Idle task.

Practical guidance:

- Assign priorities by timing criticality, not by perceived code importance.
- Keep high-priority tasks short and deterministic.
- Avoid long critical sections in high-priority tasks.
- Use a mutex, not a binary semaphore, when priority inversion matters.
- Reserve the highest priorities for genuine hard real-time work.
- Remember that `configUSE_TIME_SLICING` only rotates tasks at the same priority.

A useful utilization check for a simple periodic task set is:

\[
U = \sum_{i=1}^{n} \frac{C_i}{T_i}
\]

where \(C_i\) is worst-case execution time and \(T_i\) is the period. Leave headroom for interrupts, kernel overhead, and background work; a low average utilization does not prove that deadlines are met.

### 5.3 Periodic tasks

Use `vTaskDelay()` for a simple relative delay. Do not use it as the timing basis for a fixed-frequency loop: the time spent executing the loop body is added to the period.

```c
void periodicTask( void * parameters )
{
    TickType_t lastWakeTime = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS( 10U );
    BaseType_t delayed;

    ( void ) parameters;

    for( ; ; )
    {
        doWork();

        delayed = xTaskDelayUntil( &lastWakeTime, period );

        if( delayed == pdFALSE )
        {
            /* The next wake time was already in the past. */
        }
    }
}
```

`xTaskDelayUntil()` uses an absolute wake time and avoids cumulative drift. V11.3.1 also provides `xTaskPeriodicDelay()`. It returns the number of times `xTimeIncrement` was added to `pxPreviousWakeTime`: `0` on the first call or when not enough time has elapsed, `1` in the normal case, and more than `1` when periods were skipped, such as after a long suspension (`include/task.h:896-931`). Like `xTaskDelayUntil()`, it requires `INCLUDE_xTaskDelayUntil == 1`.

### 5.4 Event-driven tasks

Prefer blocking on an object instead of polling:

```c
for( ; ; )
{
    if( xQueueReceive( commandQueue, &command, portMAX_DELAY ) == pdTRUE )
    {
        handleCommand( &command );
    }
}
```

A task that blocks consumes no CPU time until an event or timeout occurs.

### 5.5 Stack sizing

Stack depth is expressed in `StackType_t` words, not bytes. During development:

1. Set `configCHECK_FOR_STACK_OVERFLOW` to `1` or `2`.
2. Implement `vApplicationStackOverflowHook()`.
3. Enable `INCLUDE_uxTaskGetStackHighWaterMark`.
4. Measure high-water marks under worst-case load.
5. Add margin for interrupt nesting and library calls.

Formatting functions such as `snprintf()` can consume substantial stack and code space; enable them only when needed.

---

## 6. IPC selection guide

| Need | Preferred primitive | Reason |
|---|---|---|
| One producer, one consumer, data payload | Queue | By-value copy, blocking, ISR-safe API |
| One task signals another with a bit/count/value | Direct task notification | Fastest and smallest; stored in the target TCB |
| One task waits for several queues | Queue set | Common wait point |
| Protect a short shared resource | Mutex | Ownership and priority inheritance |
| Count available resources | Counting semaphore | N-token model |
| Signal an event from an ISR | Binary semaphore or task notification | ISR-safe give/notify path |
| Wait for several logical flags | Event group | Bitmask wait, any bits or all bits |
| Synchronize several tasks at a barrier | `xEventGroupSync()` | Built-in rendezvous support |
| Byte stream from an ISR to a task | Stream buffer | Continuous byte stream; still requires an explicit `xStreamBufferSend*()` call |
| Variable-length discrete messages | Message buffer | Length-prefixed framing |
| Cross-core or module boundary data flow | Queue or stream buffer | Clear ownership and blocking behavior |

### 6.1 Queues

Queues copy each item into internal storage. Store small fixed-size structures, or pointers to larger buffers with a clear ownership protocol.

```c
typedef struct
{
    uint8_t  id;
    uint32_t value;
} Command_t;

static QueueHandle_t commandQueue;

void appInit( void )
{
    commandQueue = xQueueCreate( 8U, sizeof( Command_t ) );
    configASSERT( commandQueue != NULL );
}

void sendCommand( uint8_t id, uint32_t value )
{
    Command_t command = { id, value };

    if( xQueueSend( commandQueue, &command, pdMS_TO_TICKS( 10U ) ) != pdTRUE )
    {
        /* Handle timeout: log, drop, or retry according to policy. */
    }
}

void commandTask( void * parameters )
{
    Command_t command;

    ( void ) parameters;

    for( ; ; )
    {
        if( xQueueReceive( commandQueue, &command, portMAX_DELAY ) == pdTRUE )
        {
            handleCommand( &command );
        }
    }
}
```

Important constraints:

- `xQueueOverwrite()` is intended for a queue of length one.
- `xQueuePeek()` does not remove the item.
- ISR calls use `xQueueSendFromISR()`, `xQueueReceiveFromISR()`, and related functions.
- For queue sets, select the ready queue first and then read from that handle.

### 6.2 Semaphores and mutexes

A newly created binary semaphore is empty. Give it before a task can take it.

```c
SemaphoreHandle_t doneSemaphore = xSemaphoreCreateBinary();
configASSERT( doneSemaphore != NULL );

/* Producer */
( void ) xSemaphoreGive( doneSemaphore );

/* Consumer */
if( xSemaphoreTake( doneSemaphore, portMAX_DELAY ) == pdTRUE )
{
    /* Work is complete. */
}
```

Use a mutex for shared resources:

```c
static SemaphoreHandle_t busMutex;

void appInit( void )
{
    busMutex = xSemaphoreCreateMutex();
    configASSERT( busMutex != NULL );
}

bool writeBus( const uint8_t * data, size_t length )
{
    bool result = false;

    if( xSemaphoreTake( busMutex, pdMS_TO_TICKS( 50U ) ) == pdTRUE )
    {
        result = busWrite( data, length );
        ( void ) xSemaphoreGive( busMutex );
    }

    return result;
}
```

Rules:

- Take and give a recursive mutex the same number of times.
- Never use a mutex in an ISR.
- Keep mutex-protected regions short.
- Binary and counting semaphores do not provide priority inheritance.

### 6.3 Direct task notifications

Notifications avoid allocating a separate kernel object. The default functions use notification index `0`; indexed variants support additional slots.

```c
static TaskHandle_t workerTaskHandle;

void notifyWorker( void )
{
    if( workerTaskHandle != NULL )
    {
        ( void ) xTaskNotifyGive( workerTaskHandle );
    }
}

void workerTask( void * parameters )
{
    ( void ) parameters;

    for( ; ; )
    {
        ( void ) ulTaskNotifyTake( pdTRUE, portMAX_DELAY );
        processWork();
    }
}
```

`pdTRUE` clears the notification count on exit. Use `pdFALSE` to consume one count at a time.

Notification actions include no action, bit setting, incrementing, overwrite, and set-without-overwrite. Choose overwrite semantics deliberately: `eSetValueWithOverwrite` can discard an unread value.

### 6.4 Event groups

Event groups are suitable for multi-condition waits.

```c
#define EVENT_NETWORK_UP    ( 1UL << 0 )
#define EVENT_TIME_SYNCED   ( 1UL << 1 )

static EventGroupHandle_t systemEvents;

void appInit( void )
{
    systemEvents = xEventGroupCreate();
    configASSERT( systemEvents != NULL );
}

void readyTask( void * parameters )
{
    const EventBits_t required = EVENT_NETWORK_UP | EVENT_TIME_SYNCED;

    ( void ) parameters;

    ( void ) xEventGroupWaitBits( systemEvents,
                                  required,
                                  pdFALSE,
                                  pdTRUE,
                                  portMAX_DELAY );

    startApplication();
}
```

Use `xWaitForAllBits == pdFALSE` to wait for any requested bit. From an ISR, call `xEventGroupSetBitsFromISR()`; the actual set operation is deferred to the timer daemon. This API is compiled only when both `INCLUDE_xTimerPendFunctionCall == 1` and `configUSE_TIMERS == 1` (`event_groups.c:815-833`), and it must not be called from a critical section.

### 6.5 Stream and message buffers

Stream buffers carry a continuous byte stream:

```c
StreamBufferHandle_t rxStream = xStreamBufferCreate( 256U, 1U );

size_t n = xStreamBufferReceive( rxStream, buffer, sizeof( buffer ), portMAX_DELAY );
```

Message buffers preserve message boundaries:

```c
MessageBufferHandle_t messageBuffer = xMessageBufferCreate( 256U );

( void ) xMessageBufferSend( messageBuffer, payload, payloadLength, portMAX_DELAY );
```

Each message buffer record includes a length field of type `configMESSAGE_BUFFER_LENGTH_TYPE`, which defaults to `size_t` but can be narrowed (`FreeRTOSConfig.h:183-188`), so framing overhead is visible in RAM usage. Both buffer types assume a single writer and single reader; serialize additional writers or readers in the application.

---

## 7. Interrupt handling

### 7.1 Rules

- Only call `...FromISR` APIs from an ISR.
- Never block in an ISR.
- Never take a mutex in an ISR.
- For APIs that accept `pxHigherPriorityTaskWoken`, pass a valid initialized pointer and check its output.
- Call `portYIELD_FROM_ISR()` or `portEND_SWITCHING_ISR()` before returning when requested.
- Keep very high priority interrupts free of FreeRTOS API calls.
- Clear the hardware interrupt source as required by the MCU.

### 7.2 Deferred processing pattern

```c
static QueueHandle_t eventQueue;

void Peripheral_IRQHandler( void )
{
    BaseType_t higherPriorityTaskWoken = pdFALSE;
    uint32_t event = peripheralReadAndClearStatus();

    if( event != 0U )
    {
        ( void ) xQueueSendFromISR( eventQueue,
                                    &event,
                                    &higherPriorityTaskWoken );
    }

    portYIELD_FROM_ISR( higherPriorityTaskWoken );
}

void eventTask( void * parameters )
{
    uint32_t event;

    ( void ) parameters;

    for( ; ; )
    {
        if( xQueueReceive( eventQueue, &event, portMAX_DELAY ) == pdTRUE )
        {
            processEvent( event );
        }
    }
}
```

This pattern keeps the ISR short and moves application logic into a task where blocking APIs are legal.

### 7.3 Interrupt priority boundary

`configMAX_SYSCALL_INTERRUPT_PRIORITY` defines the priority boundary for safe FreeRTOS API use. Interrupts with higher urgency are not masked by the kernel and must not call FreeRTOS APIs. On Cortex-M, priority values and numeric ordering are inverted relative to human intuition; always follow the port documentation and use the port's priority assertion macros.

---

## 8. Memory management

### 8.1 Choosing a heap

| Heap | Use when | Avoid when |
|---|---|---|
| `heap_1` | All allocations happen at startup and objects are never deleted | Objects are created/deleted repeatedly |
| `heap_2` | Legacy compatibility with fixed-size allocations | Variable-sized allocations cause fragmentation |
| `heap_3` | A toolchain-managed heap is already configured | Deterministic allocator behavior is required |
| `heap_4` | General dynamic allocation with coalescing | Zero fragmentation risk is required |
| `heap_5` | Heap spans several non-contiguous memory regions | Region setup is not carefully controlled |
| No heap | Fully static allocation | Any dynamic `x...Create()` API is used |

For `heap_5`, call `vPortDefineHeapRegions()` before any allocation. Regions must be ordered by increasing start address and terminated by `{ NULL, 0 }`.

### 8.2 Allocation policy guidance

Use static allocation when:

- the system has fixed object counts;
- determinism is required;
- certification or safety analysis needs bounded memory;
- dynamic failure paths are undesirable.

Use dynamic allocation when:

- object counts vary at runtime;
- RAM must be shared between features;
- a general-purpose embedded allocator is acceptable.

Mixed allocation is valid. Track which objects own their memory; the kernel stores an allocation flag where both modes are enabled.

### 8.3 Failure handling

Dynamic creation APIs can fail. Always check handles and status values:

```c
QueueHandle_t queue = xQueueCreate( 16U, sizeof( uint32_t ) );

if( queue == NULL )
{
    /* Enter safe mode, report failure, or simplify the feature. */
}
```

Enable `configUSE_MALLOC_FAILED_HOOK` and implement `vApplicationMallocFailedHook()` for development builds. Monitor `xPortGetMinimumEverFreeHeapSize()` during stress testing.

---

## 9. Software timers

Software timers run in a daemon task. They are suitable for non-critical periodic actions such as UI refreshes or slow policy checks, not for hard real-time control.

```c
static void heartbeatCallback( TimerHandle_t timer )
{
    ( void ) timer;
    toggleHeartbeatLED();
}

void appInit( void )
{
    TimerHandle_t heartbeat = xTimerCreate( "heartbeat",
                                            pdMS_TO_TICKS( 500U ),
                                            pdTRUE,
                                            NULL,
                                            heartbeatCallback );

    configASSERT( heartbeat != NULL );
    ( void ) xTimerStart( heartbeat, 0U );
}
```

Configuration:

- `configUSE_TIMERS` must be `1`.
- `timers.c` must be in the build.
- `configTIMER_TASK_PRIORITY` controls callback latency.
- `configTIMER_TASK_STACK_DEPTH` limits callback stack use.
- `configTIMER_QUEUE_LENGTH` bounds pending timer commands.

Timer callbacks must not block. If a callback calls a timer API, use a zero block time to avoid deadlock with the daemon task.

---

## 10. Power management

Tickless idle can be enabled with `configUSE_TICKLESS_IDLE`. The Idle task asks the port to suppress ticks when the expected idle time is at least `configEXPECTED_IDLE_TIME_BEFORE_SLEEP`.

Application considerations:

- Ensure wake-up sources are configured by the port.
- Validate clock accuracy after wake.
- Do not assume all peripherals retain state in deep sleep.
- Do not block in the Idle hook.
- Use `configPRE_SLEEP_PROCESSING()` and `configPOST_SLEEP_PROCESSING()` only for safe, port-approved operations.

Power management is a hardware/software co-design problem; kernel tick suppression alone does not guarantee low power.

---

## 11. Multicore, MPU, and TrustZone notes

### 11.1 SMP

When `configNUMBER_OF_CORES > 1`, consider:

- `configUSE_CORE_AFFINITY` and per-task affinity masks;
- `configRUN_MULTIPLE_PRIORITIES`;
- `configIDLE_AFFINITY`;
- `configTIMER_SERVICE_TASK_CORE_AFFINITY`;
- shared-memory synchronization and cache coherence;
- port-specific interrupt routing.

Start with a single-core configuration unless there is a measured need for SMP. Multicore determinism is harder to reason about than single-core preemptive scheduling.

### 11.2 MPU and TrustZone

MPU-enabled ports place privileged/unprivileged boundaries around tasks and kernel calls. Application designers must define valid memory regions, stack permissions, and peripheral access rules. TrustZone-aware ports add secure/non-secure partitioning, but security depends on the complete system design, not only on the RTOS port.

---

## 12. Configuration reference

`FreeRTOSConfig.h` is the primary application-facing configuration file. The template is at `FreeRTOS/FreeRTOS-Kernel/examples/template_configuration/FreeRTOSConfig.h`.

| Area | Key options | Application impact |
|---|---|---|
| Clock and tick | `configCPU_CLOCK_HZ`, `configTICK_RATE_HZ`, and port-specific `configSYSTICK_CLOCK_HZ` (Cortex-M ports) | Time resolution and tick overhead |
| Scheduling | `configUSE_PREEMPTION`, `configUSE_TIME_SLICING`, `configMAX_PRIORITIES`, `configIDLE_SHOULD_YIELD` | Task response and fairness |
| Memory | `configSUPPORT_STATIC_ALLOCATION`, `configSUPPORT_DYNAMIC_ALLOCATION`, `configTOTAL_HEAP_SIZE` | Object creation model and RAM budget |
| IPC | `configUSE_MUTEXES`, `configUSE_RECURSIVE_MUTEXES`, `configUSE_COUNTING_SEMAPHORES`, `configUSE_TASK_NOTIFICATIONS`, `configUSE_EVENT_GROUPS`, `configUSE_STREAM_BUFFERS`, `configUSE_QUEUE_SETS` | Available APIs and code size |
| Timers | `configUSE_TIMERS` and daemon settings | Timer callback latency and RAM |
| Diagnostics | `configASSERT`, `configCHECK_FOR_STACK_OVERFLOW`, `configUSE_TRACE_FACILITY`, `configGENERATE_RUN_TIME_STATS` | Debug visibility and overhead |
| Hooks | `configUSE_IDLE_HOOK`, `configUSE_TICK_HOOK`, `configUSE_MALLOC_FAILED_HOOK`, `configUSE_DAEMON_TASK_STARTUP_HOOK` | Application callbacks |
| ISR boundary | `configMAX_SYSCALL_INTERRUPT_PRIORITY`, `configKERNEL_INTERRUPT_PRIORITY` | Which interrupts may call the kernel |
| API removal | `INCLUDE_vTaskDelete`, `INCLUDE_vTaskSuspend`, `INCLUDE_xTaskDelayUntil`, `INCLUDE_xTimerPendFunctionCall`, etc. | Which API functions exist in the binary |

Treat configuration changes as code changes: review them, build them in CI, and validate API availability after each change.

---

## 13. Diagnostics and failure handling

### 13.1 Hooks

Implement only the hooks enabled in configuration:

```c
void vApplicationMallocFailedHook( void )
{
    taskDISABLE_INTERRUPTS();
    for( ; ; )
    {
    }
}

void vApplicationStackOverflowHook( TaskHandle_t task, char * taskName )
{
    ( void ) task;
    ( void ) taskName;

    taskDISABLE_INTERRUPTS();
    for( ; ; )
    {
    }
}
```

Production systems should record diagnostics, switch to a safe state, or reset according to the product's fault policy.

### 13.2 Recommended instrumentation

- `configASSERT()` in all development and test builds.
- Stack high-water measurements for every task.
- Minimum free heap tracking for dynamic builds.
- Run-time statistics for CPU hotspot analysis, with `configGENERATE_RUN_TIME_STATS == 1` and an application-provided time base.
- Trace hooks for scheduling and latency analysis.
- Queue registry for kernel-aware debugging.
- Watchdogs supervised by a high-integrity task or hardware monitor.

---

## 14. Common pitfalls

| Pitfall | Symptom | Correct approach |
|---|---|---|
| Using `vTaskDelay()` for a fixed period | Drifting control loop | Use `xTaskDelayUntil()` or `xTaskPeriodicDelay()` |
| Blocking in an ISR | Hard fault, assertion, scheduler corruption | Call only `...FromISR` APIs and defer work |
| Ignoring `pxHigherPriorityTaskWoken` | Delayed response after an ISR | Call `portYIELD_FROM_ISR()` when requested |
| Using a mutex from an ISR | Assertion or undefined behavior | Use a semaphore or task notification |
| Assuming binary semaphores prevent priority inversion | Latency spikes | Use a mutex |
| Stack size in bytes instead of words | Overflow or wasted RAM | Size in `StackType_t` words |
| Forgetting to give a binary semaphore at startup | Consumer never wakes | Give it after creation or signal from an event |
| Multiple writers to a stream buffer | Corrupted or interleaved bytes | Serialize writers |
| Blocking timer callback | Timer daemon deadlock | Use zero block time in callbacks |
| Deleting an object with blocked tasks | Assertions or corruption | Ensure no task is blocked before deletion |
| Not checking dynamic allocation handles | Null-pointer failure later | Check every create/malloc result |
| Very high tick rate | Excessive interrupt overhead | Choose the coarsest tick that meets timing needs |
| Long critical sections | Increased interrupt latency | Use short critical sections or a mutex |
| Undefined `configASSERT()` | Silent failures | Define an assertion policy |

---

## 15. API map by header

| Header | Main APIs |
|---|---|
| `FreeRTOS.h` | Configuration contracts, `pdTRUE`/`pdFALSE`, `pdMS_TO_TICKS()`, `configASSERT()` |
| `task.h` | Task creation/deletion, scheduling control, delays, notifications, stack and state queries |
| `queue.h` | Queue create/send/receive/peek/overwrite, queue sets, ISR variants |
| `semphr.h` | Binary/counting semaphores, mutexes, recursive mutexes, ISR give/take |
| `event_groups.h` | Event bit set/clear/wait/sync, ISR set |
| `stream_buffer.h` | Byte-stream send/receive and ISR variants |
| `message_buffer.h` | Length-prefixed message send/receive and ISR variants |
| `timers.h` | Software timer create/start/stop/reset/change period |
| `portable.h` | `pvPortMalloc()`, `vPortFree()`, heap monitoring, heap regions |
| `croutine.h` | Optional co-routine APIs |

---

## 16. Validation strategy

### 16.1 Unit and integration testing

- Test each task with stubbed dependencies.
- Inject queue timeouts and allocation failures.
- Test ISR-to-task paths with simulated interrupts where possible.
- Verify initialization order and scheduler startup.
- Validate every configuration variant in CI.

### 16.2 Timing validation

- Measure worst-case task execution time.
- Measure interrupt latency and context-switch latency.
- Verify deadline margins under worst-case load.
- Stress queues near full and empty states.
- Test tick overflow and long idle periods.

### 16.3 Memory validation

- Inspect map files for stack and heap placement.
- Run with stack overflow detection at the strongest practical setting.
- Record heap high-water marks after representative workloads.
- Verify free operations for dynamic objects.
- Confirm `heap_5` region ordering and boundaries.

### 16.4 Fault injection

Recommended fault cases:

- allocation failure;
- queue send timeout;
- semaphore take timeout;
- mutex holder deletion or priority inheritance stress;
- timer command queue saturation;
- repeated ISR bursts;
- task suspension across periodic deadlines;
- watchdog recovery.

---

## 17. Source references

| Topic | Source |
|---|---|
| Version | `FreeRTOS/FreeRTOS-Kernel/include/task.h:57-60` |
| Minimal startup example | `FreeRTOS/FreeRTOS-Kernel/examples/cmake_example/main.c:65-89` |
| Scheduler startup | `FreeRTOS/FreeRTOS-Kernel/tasks.c:3742-3844` |
| Task states | `FreeRTOS/FreeRTOS-Kernel/include/task.h:108-117` |
| Delay APIs | `FreeRTOS/FreeRTOS-Kernel/include/task.h:846-1000` |
| Notification actions | `FreeRTOS/FreeRTOS-Kernel/include/task.h:119-127` |
| Queue semantics | `FreeRTOS/FreeRTOS-Kernel/queue.c:98-140` |
| Semaphore and mutex APIs | `FreeRTOS/FreeRTOS-Kernel/include/semphr.h` |
| Event group APIs and ISR gating | `FreeRTOS/FreeRTOS-Kernel/include/event_groups.h`, `FreeRTOS/FreeRTOS-Kernel/event_groups.c:815-833` |
| Stream/message buffer constraints | `FreeRTOS/FreeRTOS-Kernel/include/stream_buffer.h:35-48`, `include/message_buffer.h:30-60` |
| Heap implementations | `FreeRTOS/FreeRTOS-Kernel/portable/MemMang/heap_1.c` through `heap_5.c` |
| Static kernel memory | `FreeRTOS/FreeRTOS-Kernel/tasks.c:8846-8908` |
| Timer constraints | `FreeRTOS/FreeRTOS-Kernel/include/timers.h` |
| `INCLUDE_*` defaults | `FreeRTOS/FreeRTOS-Kernel/include/FreeRTOS.h:218-306` |
| Configuration template | `FreeRTOS/FreeRTOS-Kernel/examples/template_configuration/FreeRTOSConfig.h` |
| Build integration | `FreeRTOS/FreeRTOS-Kernel/README.md:39-105`, `CMakeLists.txt:1-16` |

---

## 18. Closing guidance

A successful FreeRTOS application is usually not the one that uses the most features. It is the one with clear task boundaries, deliberate priorities, short interrupt handlers, bounded memory, explicit failure policy, and a configuration that contains only what the product needs. Design those properties first; the API layer will then remain straightforward to use.
