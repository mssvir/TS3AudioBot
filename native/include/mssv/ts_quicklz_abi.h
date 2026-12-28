// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_QUICKLZ_ABI_H
#define MSSV_TS_QUICKLZ_ABI_H
#include "mssv/process_session.h"
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Validation bridge. Buffers must not overlap. On failure output is not usable.
// 0 success, 1 insufficient space, 2 invalid, 3 unsupported.
MSSV_SESSION_API int32_t mssv_quicklz_encode(const uint8_t* input, uint32_t size,
    uint8_t* output, uint32_t capacity, uint32_t* written);
MSSV_SESSION_API int32_t mssv_quicklz_decode(const uint8_t* input, uint32_t size,
    uint8_t* output, uint32_t capacity, uint32_t* written);
#ifdef __cplusplus
}
#endif
#endif
