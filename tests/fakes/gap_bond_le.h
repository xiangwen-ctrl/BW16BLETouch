#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GAP_CAUSE_SUCCESS = 0x00,
    GAP_CAUSE_NON_CONN = 0x06,
    GAP_CAUSE_INVALID_PARAM = 0x02,
    GAP_CAUSE_SEND_REQ_FAILED = 0x05
} T_GAP_CAUSE;

typedef enum {
    GAP_SEC_LEVEL_NO = 0x00,
    GAP_SEC_LEVEL_UNAUTHEN = 0x04,
    GAP_SEC_LEVEL_AUTHEN = 0x05,
    GAP_SEC_LEVEL_SC_UNAUTHEN = 0x07,
    GAP_SEC_LEVEL_SC_AUTHEN = 0x08
} T_GAP_SEC_LEVEL;

inline T_GAP_CAUSE le_bond_get_sec_level(uint8_t conn_id, T_GAP_SEC_LEVEL* p_type) {
    if (conn_id != 0 || !p_type || !linkUp) return GAP_CAUSE_NON_CONN;
    *p_type = static_cast<T_GAP_SEC_LEVEL>(fakeGap().secLevel);
    return GAP_CAUSE_SUCCESS;
}

inline void le_bond_clear_all_keys(void) {
    ++fakeGap().clearBondsCalls;
    fakeGap().bondNum = 0;
    fakeGap().hasBondedCccd = false;
}

#ifdef __cplusplus
}
#endif
