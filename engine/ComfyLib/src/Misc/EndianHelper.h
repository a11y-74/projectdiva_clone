#pragma once
#include "Types.h"
#if defined(_WIN32)
#include <intrin.h>
#endif

namespace Comfy::Util
{
#if defined(_WIN32)
	inline u16 Swap16(u16 value) { return _byteswap_ushort(value); }
	inline u32 Swap32(u32 value) { return _byteswap_ulong(value); }
	inline u64 Swap64(u64 value) { return _byteswap_uint64(value); }
#else
	inline u16 Swap16(u16 value) { return __builtin_bswap16(value); }
	inline u32 Swap32(u32 value) { return __builtin_bswap32(value); }
	inline u64 Swap64(u64 value) { return __builtin_bswap64(value); }
#endif
	inline i16 ByteSwapI16(i16 value) { return static_cast<i16>(Swap16(static_cast<u16>(value))); }
	inline u16 ByteSwapU16(u16 value) { return Swap16(value); }

	inline i32 ByteSwapI32(i32 value) { return static_cast<i32>(Swap32(static_cast<u32>(value))); }
	inline u32 ByteSwapU32(u32 value) { return Swap32(value); }

	inline i64 ByteSwapI64(i64 value) { return static_cast<i64>(Swap64(static_cast<u64>(value))); }
	inline u64 ByteSwapU64(u64 value) { return Swap64(value); }

	inline float ByteSwapF32(float value) { u32 result = ByteSwapU32(*reinterpret_cast<u32*>(&value)); return *reinterpret_cast<float*>(&result); }
	inline double ByteSwapF64(double value) { u64 result = ByteSwapU64(*reinterpret_cast<u64*>(&value)); return *reinterpret_cast<double*>(&result); }
}
