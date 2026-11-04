#pragma once

/* Private preview diagnostics; never install this header. */
#include <stdint.h>

/* Lifetime counters (until shutdown); configure/clear do not reset them.
 * submitted = presented + replaced + busy + failed + cancelled + in_flight.
 * Presented means DXGI accepted Present, not proof of physical scanout.
 * Failed render API calls are counted by the caller, not in submitted.
 */
typedef struct
{
    uint64_t submitted;
    uint64_t presented;
    uint64_t replaced; /* Queued frames discarded after the 50 ms age limit. */
    uint64_t busy;
    uint64_t failed;
    uint64_t cancelled;
    uint64_t in_flight;
    uint64_t last_presented_id;
    uint64_t present_busy;
    uint64_t slots_busy;
    uint64_t last_busy_id;
} gvfg_preview_delivery_stats_t;
