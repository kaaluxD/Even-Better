#include "Diagnostics.hpp"

#include <algorithm>
#include <limits>

namespace evenbetter {
namespace {

template<std::size_t Size>
std::array<char, Size> sanitize(std::string_view value) {
    std::array<char, Size> result{};
    const auto count = std::min(Size - 1, value.size());
    for (std::size_t i = 0; i < count; ++i) {
        const auto ch = static_cast<unsigned char>(value[i]);
        result[i] = ch >= 32 && ch < 127 ? static_cast<char>(ch) : ' ';
    }
    return result;
}

}

void Diagnostics::record(Severity severity, std::string_view code, std::string_view message) {
    Entry entry{};
    entry.severity = severity;
    entry.code = sanitize<64>(code);
    entry.message = sanitize<384>(message);
    entry.repeats = 1;
    std::lock_guard lock(mMutex);
    entry.sequence = ++mSequence;
    if (mSize) {
        auto& last = mEntries[(mStart + mSize - 1) % Capacity];
        if (last.severity == entry.severity && last.code == entry.code && last.message == entry.message) {
            if (last.repeats != std::numeric_limits<std::uint32_t>::max()) ++last.repeats;
            return;
        }
    }
    if (mSize < Capacity) {
        mEntries[(mStart + mSize++) % Capacity] = entry;
    } else {
        mEntries[mStart] = entry;
        mStart = (mStart + 1) % Capacity;
    }
}

}
