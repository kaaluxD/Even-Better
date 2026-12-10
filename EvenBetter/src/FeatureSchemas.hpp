#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace evenbetter {

struct Settings;

std::string_view chatStatusSaved() noexcept;
std::string_view chatStatusPreview() noexcept;
std::string_view chatDraftStatus(bool valid) noexcept;
std::string buildFeatureSchema(std::size_t index, const Settings& settings,
                               std::string_view chatStatus);

}
