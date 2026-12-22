// The per-sample kernel built for AVX2 with fused multiply-add (see KernelApi.h).
//
// CMake compiles this file, and only this file, with those instructions enabled, and only for
// x86-64. Pedal calls it only after checking that the processor and the system support them.

#ifdef BRU_ARCH
 #error "KernelAvx2.cpp must choose its own namespace"
#endif
#define BRU_ARCH avx2
#include "Kernel.h"

namespace bru
{
int processSamplesAvx2 (const PedalMatrices& m, ChannelState& st, double* io, int n) noexcept
{
    return avx2::processSamples (m, st, io, n);
}
} // namespace bru
