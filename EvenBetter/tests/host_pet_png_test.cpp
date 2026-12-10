#include "PetPng.hpp"

#include <cassert>
#include <iostream>

int main() {
    using namespace evenbetter::petpng;
    // Roundtrip through our own encoder (stored zlib blocks).
    Image img;
    img.width = 7;
    img.height = 5;
    img.rgba.resize(7 * 5 * 4);
    for (std::size_t i = 0; i < img.rgba.size(); ++i)
        img.rgba[i] = static_cast<std::uint8_t>((i * 37 + 11) % 256);
    const auto encoded = encode(img);
    assert(!encoded.empty());
    const auto decoded = decode(encoded.data(), encoded.size());
    assert(decoded.valid());
    assert(decoded.width == 7 && decoded.height == 5);
    assert(decoded.rgba == img.rgba);
    // Garbage input must fail cleanly.
    const std::uint8_t junk[] = {1, 2, 3, 4, 5};
    assert(!decode(junk, sizeof(junk)).valid());
    assert(!decode(encoded.data(), 10).valid());
    std::cout << "PET PNG TEST PASS\n";
    return 0;
}
