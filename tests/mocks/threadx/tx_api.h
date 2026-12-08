/* SPDX-License-Identifier: Apache-2.0 */
#ifndef TX_API_H
#define TX_API_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned int UINT;
typedef unsigned long ULONG;
typedef void VOID;
typedef unsigned char UCHAR;
typedef char CHAR;

#ifndef TX_NULL
#define TX_NULL ((VOID *)0)
#endif

#ifndef TX_TIMER_TICKS_PER_SECOND
#define TX_TIMER_TICKS_PER_SECOND 1000UL
#endif

#define TX_SUCCESS 0x00U
#define TX_DELETED 0x01U
#define TX_NO_MEMORY 0x10U
#define TX_NOT_AVAILABLE 0x1DU
#define TX_NO_EVENTS 0x07U
#define TX_WAIT_ABORTED 0x1AU
#define TX_MUTEX_ERROR 0x1CU
#define TX_GROUP_ERROR 0x06U
#define TX_THREAD_ERROR 0x0EU
#define TX_PTR_ERROR 0x03U

#define TX_NO_WAIT 0x00000000UL
#define TX_WAIT_FOREVER 0xFFFFFFFFUL

#define TX_OR 0x00U
#define TX_OR_CLEAR 0x01U
#define TX_AND 0x02U
#define TX_AND_CLEAR 0x03U

#define TX_NO_INHERIT 0x00U
#define TX_INHERIT 0x01U

#define TX_DONT_START 0x00U
#define TX_AUTO_START 0x01U

typedef struct TX_MUTEX_STRUCT {
    const CHAR *tx_mutex_name;
    UINT tx_mutex_inherit;
    UINT tx_mutex_ownership_count;
    ULONG tx_mutex_id;
    void *_mock_slot;
} TX_MUTEX;

typedef struct TX_EVENT_FLAGS_GROUP_STRUCT {
    const CHAR *tx_event_flags_group_name;
    ULONG tx_event_flags_group_current;
    ULONG tx_event_flags_group_id;
    void *_mock_slot;
} TX_EVENT_FLAGS_GROUP;

typedef struct TX_THREAD_STRUCT {
    const CHAR *tx_thread_name;
    VOID (*tx_thread_entry)(ULONG);
    ULONG tx_thread_entry_input;
    UINT tx_thread_priority;
    ULONG tx_thread_id;
    void *_mock_slot;
} TX_THREAD;

UINT tx_mutex_create(TX_MUTEX *mutex_ptr, CHAR *name_ptr, UINT inherit);
UINT tx_mutex_delete(TX_MUTEX *mutex_ptr);
UINT tx_mutex_get(TX_MUTEX *mutex_ptr, ULONG wait_option);
UINT tx_mutex_put(TX_MUTEX *mutex_ptr);

UINT tx_event_flags_create(TX_EVENT_FLAGS_GROUP *group_ptr, CHAR *name_ptr);
UINT tx_event_flags_delete(TX_EVENT_FLAGS_GROUP *group_ptr);
UINT tx_event_flags_set(TX_EVENT_FLAGS_GROUP *group_ptr, ULONG flags_to_set, UINT set_option);
UINT tx_event_flags_get(TX_EVENT_FLAGS_GROUP *group_ptr, ULONG requested_flags, UINT get_option,
                        ULONG *actual_flags_ptr, ULONG wait_option);

UINT tx_thread_create(TX_THREAD *thread_ptr, CHAR *name_ptr, VOID (*entry_function)(ULONG), ULONG entry_input,
                      VOID *stack_start, ULONG stack_size, UINT priority, UINT preempt_threshold, ULONG time_slice,
                      UINT auto_start);
UINT tx_thread_resume(TX_THREAD *thread_ptr);
UINT tx_thread_terminate(TX_THREAD *thread_ptr);
UINT tx_thread_delete(TX_THREAD *thread_ptr);
TX_THREAD *tx_thread_identify(VOID);
VOID tx_thread_relinquish(VOID);
UINT tx_thread_sleep(ULONG timer_ticks);
ULONG tx_time_get(VOID);

/* Host test simulation helpers (not part of production vendor API). */
void odx_tx_mock_reset(void);
void odx_tx_mock_set_time(ULONG ticks);
void odx_tx_mock_advance_time(ULONG delta_ticks);
void odx_tx_mock_mutex_force_busy(TX_MUTEX *mutex_ptr, bool busy);

#ifdef __cplusplus
}
#endif

#endif /* TX_API_H */
