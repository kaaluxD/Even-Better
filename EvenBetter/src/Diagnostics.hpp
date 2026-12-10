#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>

namespace evenbetter {

enum class Severity { Info, Warning, Error };

class Diagnostics {
public:
    static constexpr std::size_t Capacity = 96;
    void record(Severity severity, std::string_view code, std::string_view message);

private:
    struct Entry {
        Severity severity{};
        std::array<char, 64> code{};
        std::array<char, 384> message{};
        std::uint32_t repeats{};
        std::uint64_t sequence{};
    };

    std::array<Entry, Capacity> mEntries{};
    std::size_t mStart{};
    std::size_t mSize{};
    std::uint64_t mSequence{};
    mutable std::mutex mMutex;
};

}
