#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include <assert.h>
#include <stddef.h>
#include <stdint.h>

#define configENABLE_MPU                                0
#define configENABLE_FPU                                1
#define configENABLE_TRUSTZONE                          0
#define configRUN_FREERTOS_SECURE_ONLY                  1
#define configMINIMAL_SECURE_STACK_SIZE                 1024

#define configUSE_PREEMPTION                            1
#define configUSE_TICKLESS_IDLE                         0
#define configUSE_PORT_OPTIMISED_TASK_SELECTION         0
#define configUSE_TIME_SLICING                          1
#define configIDLE_SHOULD_YIELD                         1

#define configCPU_CLOCK_HZ                              ( ( unsigned long ) 150000000 )
#define configTICK_RATE_HZ                              ( ( TickType_t ) 1000 )
#define configMAX_PRIORITIES                            16
#define configMINIMAL_STACK_SIZE                        ( ( configSTACK_DEPTH_TYPE ) 512 )
#define configMAX_TASK_NAME_LEN                         16
#define configTICK_TYPE_WIDTH_IN_BITS                   TICK_TYPE_WIDTH_32_BITS
#define configSTACK_DEPTH_TYPE                          uint32_t
#define configMESSAGE_BUFFER_LENGTH_TYPE                size_t
#ifndef FW_FREERTOS_HEAP_SIZE_BYTES
#define FW_FREERTOS_HEAP_SIZE_BYTES                    ( 256 * 1024 )
#endif
#define configTOTAL_HEAP_SIZE                           ( FW_FREERTOS_HEAP_SIZE_BYTES )

#define configUSE_MUTEXES                               1
#define configUSE_RECURSIVE_MUTEXES                     1
#define configUSE_COUNTING_SEMAPHORES                   1
#define configQUEUE_REGISTRY_SIZE                       8
#define configUSE_QUEUE_SETS                            1

#define configUSE_IDLE_HOOK                             0
#define configUSE_TICK_HOOK                             0
#define configCHECK_FOR_STACK_OVERFLOW                  0
#define configUSE_MALLOC_FAILED_HOOK                    0

#define configSUPPORT_DYNAMIC_ALLOCATION                1
#define configSUPPORT_STATIC_ALLOCATION                 0

#define configUSE_TIMERS                                1
#define configTIMER_TASK_PRIORITY                       ( configMAX_PRIORITIES - 1 )
#define configTIMER_QUEUE_LENGTH                        10
#define configTIMER_TASK_STACK_DEPTH                    ( ( configSTACK_DEPTH_TYPE ) 1024 )

#define configUSE_CO_ROUTINES                           0

#define configUSE_NEWLIB_REENTRANT                      0
#define configENABLE_BACKWARD_COMPATIBILITY             1
#define configNUM_THREAD_LOCAL_STORAGE_POINTERS         5

#ifndef configNUMBER_OF_CORES
#define configNUMBER_OF_CORES                           1
#endif

#if ( configNUMBER_OF_CORES > 1 )
#define configNUM_CORES                                 configNUMBER_OF_CORES
#define configUSE_CORE_AFFINITY                         1
#define configRUN_MULTIPLE_PRIORITIES                   1
#define configUSE_PASSIVE_IDLE_HOOK                     0
#endif

#define configMAX_SYSCALL_INTERRUPT_PRIORITY            16

#define INCLUDE_vTaskPrioritySet                        1
#define INCLUDE_uxTaskPriorityGet                       1
#define INCLUDE_vTaskDelete                             1
#define INCLUDE_vTaskSuspend                            1
#define INCLUDE_xTaskDelayUntil                         1
#define INCLUDE_vTaskDelay                              1
#define INCLUDE_xTaskGetSchedulerState                  1
#define INCLUDE_xTaskGetCurrentTaskHandle               1
#define INCLUDE_uxTaskGetStackHighWaterMark             1
#define INCLUDE_xTaskGetIdleTaskHandle                  1
#define INCLUDE_eTaskGetState                           1
#define INCLUDE_xTimerPendFunctionCall                  1
#define INCLUDE_xTaskAbortDelay                         1
#define INCLUDE_xTaskGetHandle                          1
#define INCLUDE_xTaskResumeFromISR                      1
#define INCLUDE_xQueueGetMutexHolder                    1
#define INCLUDE_xSemaphoreGetMutexHolder                INCLUDE_xQueueGetMutexHolder

#define configASSERT(x)                                 assert(x)

#endif /* FREERTOS_CONFIG_H */
