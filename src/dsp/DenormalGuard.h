#pragma once

#include <cmath>
#include <cstdint>

#if defined(_M_IX86) || defined(_M_X64) || defined(__x86_64__) || defined(__i386__)
#define CLONE_SIGNAL_X86_SSE 1
#include <pmmintrin.h>
#include <xmmintrin.h>
#else
#define CLONE_SIGNAL_X86_SSE 0
#endif

namespace clone_signal::dsp {

// RAII guard that enables Flush-To-Zero (FTZ) and Denormals-Are-Zero (DAZ)
// in the CPU MXCSR register for the duration of an audio process() call,
// restoring the host's exact floating-point state upon exit.
class ScopedDenormalGuard {
public:
    ScopedDenormalGuard() noexcept {
#if CLONE_SIGNAL_X86_SSE
        savedMxcsr_ = _mm_getcsr();
        // Bit 15: FTZ (_MM_FLUSH_ZERO_ON), Bit 6: DAZ (_MM_DENORMALS_ZERO_ON)
        _mm_setcsr(savedMxcsr_ | _MM_FLUSH_ZERO_ON | _MM_DENORMALS_ZERO_ON);
#endif
    }

    ~ScopedDenormalGuard() noexcept {
#if CLONE_SIGNAL_X86_SSE
        _mm_setcsr(savedMxcsr_);
#endif
    }

    ScopedDenormalGuard(const ScopedDenormalGuard&) = delete;
    ScopedDenormalGuard& operator=(const ScopedDenormalGuard&) = delete;

private:
#if CLONE_SIGNAL_X86_SSE
    unsigned int savedMxcsr_{0};
#endif
};

// Explicit software denormal flush & NaN/Inf guard for feedback/IIR state variables.
inline float flushDenormal(float x) noexcept {
    if (!std::isfinite(x)) return 0.0f;
    return (std::fabs(x) < 1.0e-24f) ? 0.0f : x;
}

inline double flushDenormal(double x) noexcept {
    if (!std::isfinite(x)) return 0.0;
    return (std::fabs(x) < 1.0e-30) ? 0.0 : x;
}

} // namespace clone_signal::dsp

