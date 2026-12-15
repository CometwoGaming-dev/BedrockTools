#pragma once

#include <cstdint>
#include <string_view>

namespace bedrocktools {

inline constexpr std::string_view Name = "PvPTrainingDummyStats";
inline constexpr std::string_view Author = "C2G";
inline constexpr std::string_view Description = "PvP training stats HUD: hits, misses, accuracy, combo. Visual only.";
inline constexpr std::string_view Version = "1.0.0";
inline constexpr std::uint32_t SdkVersion = 1;
inline constexpr std::string_view RuntimeLibrary = "libPvPDummyStats.so";

}
