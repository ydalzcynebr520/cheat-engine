// driver_base - fixed-width types for the shared headers.
//
// The same headers are compiled twice: once with the user-mode CRT and once
// inside the kernel, where <cstdint>/<cstddef> do not exist and pulling them in
// drags vcruntime + um\winioctl.h into a driver build. VEIL_KM selects a tiny
// hand-written set of typedefs instead; the WDK already provides size_t and
// the UCHAR/UINT32 families via ntdef.h.
#pragma once

#if defined(VEIL_KM)

using uint8_t = unsigned char;
using uint16_t = unsigned short;
using uint32_t = unsigned int;
using uint64_t = unsigned long long;
using int32_t = int;
using int64_t = long long;

// The kernel headers do not define offsetof; FIELD_OFFSET is the WDK equivalent and
// is what the shared layout asserts use.
#define offsetof(type, member) FIELD_OFFSET(type, member)

#else

#include <cstddef>
#include <cstdint>

#endif
