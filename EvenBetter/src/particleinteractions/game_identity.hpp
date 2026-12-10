#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
namespace cp::bedrock {
inline constexpr char kSupportedBuildId[]="c49cfa3e05869104c8915406b8865945b9d9c8a7";
// Parse a bounded ELF PT_NOTE segment. Empty if missing/malformed.
std::string gnu_build_id(const std::uint8_t* data,std::size_t size);
// Reads loaded game library PT_NOTE via dl_iterate_phdr; if unavailable or
// mismatched, future native hook bootstrap must refuse to install hooks.
std::string loaded_game_build_id();
bool matches_supported_game();
}
