#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
namespace cp::bedrock {
inline constexpr char kSupportedBuildId[]="c49cfa3e05869104c8915406b8865945b9d9c8a7";
std::string gnu_build_id(const std::uint8_t* data,std::size_t size);
std::string loaded_game_build_id();
bool matches_supported_game();
}
