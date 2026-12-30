#pragma once

#include <stdint.h>
#include "gap_bond_le.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GAP_REMOTE_ADDR_LE_PUBLIC = 0x00,
    GAP_REMOTE_ADDR_LE_RANDOM = 0x01
} T_GAP_REMOTE_ADDR_TYPE;

typedef enum {
    GAP_PARAM_CONN_INTERVAL = 0x272
} T_LE_CONN_PARAM_TYPE;

inline T_GAP_CAUSE le_get_conn_param(T_LE_CONN_PARAM_TYPE param, void* p_value, uint8_t conn_id) {
    if (conn_id != 0 || !p_value || !linkUp) return GAP_CAUSE_NON_CONN;
    if (param == GAP_PARAM_CONN_INTERVAL) {
        *static_cast<uint16_t*>(p_value) = fakeGap().connIntervalUnits;
        return GAP_CAUSE_SUCCESS;
    }
    return GAP_CAUSE_INVALID_PARAM;
}

inline bool le_get_conn_addr(uint8_t conn_id, uint8_t* bd_addr, uint8_t* bd_type) {
    if (conn_id != 0 || !linkUp || !bd_addr || !bd_type) return false;
    for (int i = 0; i < 6; ++i) bd_addr[i] = static_cast<uint8_t>(i + 1);
    *bd_type = GAP_REMOTE_ADDR_LE_PUBLIC;
    return true;
}

inline T_GAP_CAUSE le_update_conn_param(uint8_t conn_id,
                                        uint16_t conn_interval_min,
                                        uint16_t conn_interval_max,
                                        uint16_t conn_latency,
                                        uint16_t supervision_timeout,
                                        uint16_t ce_length_min,
                                        uint16_t ce_length_max) {
    if (conn_id != 0 || !linkUp) return GAP_CAUSE_NON_CONN;
    ++fakeGap().updateParamCalls;
    fakeGap().lastMinUnits = conn_interval_min;
    fakeGap().lastMaxUnits = conn_interval_max;
    fakeGap().lastLatency = conn_latency;
    fakeGap().lastTimeout = supervision_timeout;
    fakeGap().lastCeMin = ce_length_min;
    fakeGap().lastCeMax = ce_length_max;
    if (fakeGap().updateParamShouldFail) return GAP_CAUSE_SEND_REQ_FAILED;
    fakeGap().connIntervalUnits = conn_interval_min;
    return GAP_CAUSE_SUCCESS;
}

#ifdef __cplusplus
}
#endif
