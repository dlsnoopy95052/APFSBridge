// Include WinFsp's header under MinGW-w64 + C++.
// winfsp.h block-scope-declares `void _ReadWriteBarrier(void);` (MSVC intrinsic), which clashes with
// MinGW's function-like macro of the same name. Replace the macro by a real function defined once.
#pragma once
#include <windows.h>
#include <intrin.h>
#ifdef _ReadWriteBarrier
#undef _ReadWriteBarrier
#endif
extern "C" void _ReadWriteBarrier(void);
#include <winfsp/winfsp.h>
