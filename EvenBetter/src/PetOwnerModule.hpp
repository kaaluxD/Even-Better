#pragma once

#include "Diagnostics.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace evenbetter::petowner {

void setKnownOwnersPath(const std::filesystem::path& path) noexcept;
void flushKnownOwners() noexcept;

bool installHooks(Diagnostics& diagnostics) noexcept;
void setEnabled(bool enabled) noexcept;
bool isInstalled() noexcept;

// Pure formatting helpers exposed for host unit tests
[[nodiscard]] std::string sanitizeOwnerName(std::string_view rawName);
[[nodiscard]] std::string formatOwnerLine(std::string_view resolvedOwnerName);
[[nodiscard]] std::string composePetNameTag(std::string_view existingText, std::string_view ownerLine);

} // namespace evenbetter::petowner
