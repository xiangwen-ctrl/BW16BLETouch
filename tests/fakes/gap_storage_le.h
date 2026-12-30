#pragma once

#include <stdint.h>
#include "gap_conn_le.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LE_KEY_STORE_CCCD_DATA_BIT 0x40

typedef struct {
    bool is_used;
    uint8_t idx;
    uint16_t flags;
} T_LE_KEY_ENTRY;

inline uint8_t le_get_bond_dev_num(void) {
    return fakeGap().bondNum;
}

inline T_LE_KEY_ENTRY* le_find_key_entry(uint8_t* bd_addr, T_GAP_REMOTE_ADDR_TYPE bd_type) {
    (void)bd_addr;
    (void)bd_type;
    static T_LE_KEY_ENTRY entry{};
    if (!fakeGap().bondNum) return nullptr;
    entry.is_used = true;
    entry.idx = 0;
    entry.flags = fakeGap().hasBondedCccd ? LE_KEY_STORE_CCCD_DATA_BIT : 0;
    return &entry;
}

#ifdef __cplusplus
}
#endif
