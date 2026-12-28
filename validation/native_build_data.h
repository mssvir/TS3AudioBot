// Licensed under OSL-3.0. Validation-only identity, not a release header.
#pragma once
#include "mssv/native_system_data.h"
namespace mssv::validation {
inline NativeBuildData build_data(){
    return {"0.0.0-validation","validation","validation","validation"};
}
}
