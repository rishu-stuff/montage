// Montage — the processor's wide registers, left as ordinary code expects them.
//
// On x86, code for its older instructions (all of ours, and the compilers' default) is slowed down many times over after
// other code has used the upper halves of the wide (AVX) registers and not cleared them: each switch from there to a
// function of the C library written for the newer ones (pow, exp, log, sin) then waits. Libraries are meant to clear them
// when they return, but Qt's drawing does not always, and a thread takes over the state of the one that starts it. So one
// ellipse drawn as the window came up made every power in a picture effect 25 times as slow, in every thread, for as long as the program ran.
#pragma once

namespace montage {

// Called where a piece of work begins (a thread, a band of a picture, an effect, a block of sound). It takes
// next to no time, and changes no value.
inline void clearWideRegisters() {
#if (defined(__x86_64__) || defined(__i386__)) && defined(__GNUC__) && !defined(__AVX__)
    static const bool wide = [] {
        __builtin_cpu_init();
        return __builtin_cpu_supports("avx") != 0;
    }();
    // (the lower halves, all that code built without them uses, stay as they are)
    if (wide) __asm__ volatile("vzeroupper" : : : "memory");
#endif
}

}  // namespace montage
