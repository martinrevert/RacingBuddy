#pragma once

#include <cstring>
#include <cstdint>
#include <ctime>
#include <string.h>
#include <tchar.h>
#include <time.h>

// Official upstream iRacing SDK definitions from third_party/irsdk submodule
#include <irsdk_defines.h>

namespace rb::irsdk {

inline constexpr int32_t kVersion = IRSDK_VER;
inline constexpr int32_t kMaxBufs = IRSDK_MAX_BUFS;
inline constexpr int32_t kMaxString = IRSDK_MAX_STRING;
inline constexpr int32_t kMaxDesc = IRSDK_MAX_DESC;
inline constexpr int32_t kStatusConnected = irsdk_stConnected;

enum class VarType : int32_t {
    Char = irsdk_char,
    Bool = irsdk_bool,
    Int = irsdk_int,
    BitField = irsdk_bitField,
    Float = irsdk_float,
    Double = irsdk_double
};

[[nodiscard]] constexpr std::size_t VarTypeSize(VarType type) noexcept {
    const int idx = static_cast<int>(type);
    if (idx < 0 || idx >= irsdk_ETCount) {
        return 0;
    }
    return static_cast<std::size_t>(irsdk_VarTypeBytes[idx]);
}

using VarBuf = ::irsdk_varBuf;
using Header = ::irsdk_header;
using VarHeader = ::irsdk_varHeader;
using DiskSubHeader = ::irsdk_diskSubHeader;

static_assert(sizeof(VarBuf) == 16, "iRSDK VarBuf must be 16 bytes.");
static_assert(sizeof(Header) == 112, "iRSDK Header must be 112 bytes.");
static_assert(sizeof(VarHeader) == 144, "iRSDK VarHeader must be 144 bytes.");
static_assert(sizeof(DiskSubHeader) == 32, "iRSDK DiskSubHeader must be 32 bytes.");

} // namespace rb::irsdk
