// Compile-time ABI link stub for PICO's system /system/lib64/libtianti_shm_dynamic.so.
// Never distributed or installed on device; compiled only during build with
// -Wl,-soname,libtianti_shm_dynamic.so so libHandTracking.so links cleanly in CI
// without bundling any proprietary PICO binary.

#include "pico_handtracking_abi.h"

#define TIANTI_EXPORT __attribute__((visibility("default")))

namespace waterdrop {

TIANTI_EXPORT NamedSharedMemoryHolder::NamedSharedMemoryHolder(const NamedSharedMemoryParams& params)
    : memory_(), params_(params), inited_(false) {}

TIANTI_EXPORT NamedSharedMemoryHolder::~NamedSharedMemoryHolder() = default;

TIANTI_EXPORT bool NamedSharedMemoryHolder::Init() {
    return false;
}

TIANTI_EXPORT bool NamedSharedMemoryHolder::TryLockMemory(int /*timeout_ms*/) {
    return false;
}

TIANTI_EXPORT bool NamedSharedMemoryHolder::GetMemory(void** /*out_ptr*/) {
    return false;
}

TIANTI_EXPORT void NamedSharedMemoryHolder::UnLockMemory() {}

} // namespace waterdrop
