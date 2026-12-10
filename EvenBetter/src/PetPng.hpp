#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

/* Minimal PNG codec for the CustomizePet folder: decode user-supplied
   8-bit PNGs (color types 0/2/3/4/6, non-interlaced) to RGBA, and encode
   RGBA as a valid PNG (zlib stored blocks). No external dependencies.
   Anything unsupported simply fails and the caller falls back to the
   built-in pet frames. */

namespace evenbetter::petpng {

struct Image {
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<std::uint8_t> rgba;  // width * height * 4
    bool valid() const noexcept {
        return width > 0 && height > 0 && rgba.size() == width * height * 4;
    }
};

namespace detail {

inline std::uint32_t readBe32(const std::uint8_t* p) noexcept {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16)
         | (std::uint32_t{p[2]} << 8) | std::uint32_t{p[3]};
}

/* --- DEFLATE (RFC 1951) + zlib (RFC 1950) inflate ---------------------- */

struct BitReader {
    const std::uint8_t* data{};
    std::size_t size{};
    std::size_t pos{};
    std::uint32_t bits{};
    std::size_t bitCount{};

    bool fill(std::size_t need) noexcept {
        while (bitCount < need) {
            if (pos >= size) return false;
            bits |= std::uint32_t{data[pos++]} << bitCount;
            bitCount += 8;
        }
        return true;
    }
    bool take(std::size_t count, std::uint32_t& value) noexcept {
        if (!fill(count)) return false;
        value = bits & ((count == 32) ? 0xffffffffu : ((1u << count) - 1u));
        bits >>= count;
        bitCount -= count;
        return true;
    }
};

struct Huffman {
    // Canonical Huffman decoding by counting codes per length.
    std::array<std::uint16_t, 16> counts{};
    std::vector<std::uint16_t> symbols;

    bool build(const std::uint8_t* lengths, std::size_t count) noexcept {
        counts.fill(0);
        for (std::size_t i = 0; i < count; ++i) {
            if (lengths[i] > 15) return false;
            if (lengths[i]) ++counts[lengths[i]];
        }
        counts[0] = 0;
        std::array<std::uint16_t, 16> offsets{};
        for (int i = 1; i < 16; ++i) offsets[i] = offsets[i - 1] + counts[i - 1];
        symbols.assign(count, 0);
        for (std::size_t i = 0; i < count; ++i)
            if (lengths[i]) symbols[offsets[lengths[i]]++] = static_cast<std::uint16_t>(i);
        return true;
    }

    bool decode(BitReader& reader, std::uint32_t& value) const noexcept {
        std::int32_t code = 0;
        std::int32_t first = 0;
        std::int32_t index = 0;
        for (int len = 1; len < 16; ++len) {
            std::uint32_t bit{};
            if (!reader.take(1, bit)) return false;
            code |= static_cast<std::int32_t>(bit);
            const std::int32_t count = counts[len];
            if (code - first < count) {
                const std::size_t slot = static_cast<std::size_t>(index + (code - first));
                if (slot >= symbols.size()) return false;
                value = symbols[slot];
                return true;
            }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return false;
    }
};

inline bool inflateBlock(BitReader& reader, const Huffman& lit, const Huffman& dist,
                         std::vector<std::uint8_t>& out) noexcept {
    static constexpr std::uint16_t kLengthBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr std::uint8_t kLengthExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr std::uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577};
    static constexpr std::uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        std::uint32_t symbol{};
        if (!lit.decode(reader, symbol)) return false;
        if (symbol < 256) {
            out.push_back(static_cast<std::uint8_t>(symbol));
            continue;
        }
        if (symbol == 256) return true;
        symbol -= 257;
        if (symbol >= 29) return false;
        std::uint32_t extra{};
        if (kLengthExtra[symbol] && !reader.take(kLengthExtra[symbol], extra)) return false;
        const std::size_t length = kLengthBase[symbol] + extra;
        std::uint32_t distSymbol{};
        if (!dist.decode(reader, distSymbol) || distSymbol >= 30) return false;
        extra = 0;
        if (kDistExtra[distSymbol] && !reader.take(kDistExtra[distSymbol], extra)) return false;
        const std::size_t distance = kDistBase[distSymbol] + extra;
        if (distance > out.size()) return false;
        const std::size_t from = out.size() - distance;
        for (std::size_t i = 0; i < length; ++i) {
            const std::uint8_t byte = out[from + i];
            out.push_back(byte);
        }
    }
}

inline bool inflate(const std::uint8_t* data, std::size_t size,
                    std::vector<std::uint8_t>& out) noexcept {
    if (size < 2) return false;
    BitReader reader{data + 2, size - 2, 0, 0, 0};  // skip zlib header
    for (;;) {
        std::uint32_t finalBlock{}, type{};
        if (!reader.take(1, finalBlock) || !reader.take(2, type)) return false;
        if (type == 0) {
            // Stored: drop to byte boundary in the underlying stream.
            const std::size_t consumedBits = reader.pos * 8 - reader.bitCount;
            std::size_t bytePos = (consumedBits + 7) / 8;
            if (bytePos + 4 > reader.size) return false;
            const std::uint16_t len = static_cast<std::uint16_t>(reader.data[bytePos])
                | (std::uint16_t{reader.data[bytePos + 1]} << 8);
            const std::uint16_t nlen = static_cast<std::uint16_t>(reader.data[bytePos + 2])
                | (std::uint16_t{reader.data[bytePos + 3]} << 8);
            if (static_cast<std::uint16_t>(len ^ 0xffffu) != nlen) return false;
            bytePos += 4;
            if (bytePos + len > reader.size) return false;
            out.insert(out.end(), reader.data + bytePos, reader.data + bytePos + len);
            reader.pos = bytePos + len;
            reader.bits = 0;
            reader.bitCount = 0;
        } else if (type == 1 || type == 2) {
            Huffman lit, dist;
            if (type == 1) {
                std::array<std::uint8_t, 288> litLengths{};
                for (int i = 0; i < 144; ++i) litLengths[i] = 8;
                for (int i = 144; i < 256; ++i) litLengths[i] = 9;
                for (int i = 256; i < 280; ++i) litLengths[i] = 7;
                for (int i = 280; i < 288; ++i) litLengths[i] = 8;
                std::array<std::uint8_t, 30> distLengths{};
                distLengths.fill(5);
                if (!lit.build(litLengths.data(), 288)) return false;
                if (!dist.build(distLengths.data(), 30)) return false;
            } else {
                std::uint32_t hlit{}, hdist{}, hclen{};
                if (!reader.take(5, hlit) || !reader.take(5, hdist) || !reader.take(4, hclen))
                    return false;
                hlit += 257; hdist += 1; hclen += 4;
                if (hlit > 288 || hdist > 32) return false;
                static constexpr std::uint8_t kOrder[19] = {
                    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
                std::array<std::uint8_t, 19> codeLengths{};
                for (std::uint32_t i = 0; i < hclen; ++i) {
                    std::uint32_t v{};
                    if (!reader.take(3, v)) return false;
                    codeLengths[kOrder[i]] = static_cast<std::uint8_t>(v);
                }
                Huffman codeHuff;
                if (!codeHuff.build(codeLengths.data(), 19)) return false;
                std::array<std::uint8_t, 320> lengths{};
                std::size_t total = hlit + hdist;
                std::size_t i = 0;
                while (i < total) {
                    std::uint32_t symbol{};
                    if (!codeHuff.decode(reader, symbol)) return false;
                    if (symbol < 16) {
                        lengths[i++] = static_cast<std::uint8_t>(symbol);
                    } else if (symbol == 16) {
                        if (i == 0) return false;
                        std::uint32_t extra{};
                        if (!reader.take(2, extra)) return false;
                        const std::uint8_t prev = lengths[i - 1];
                        for (std::uint32_t n = 0; n < 3 + extra; ++n) {
                            if (i >= total) return false;
                            lengths[i++] = prev;
                        }
                    } else {
                        std::uint32_t extra{};
                        const std::size_t repeat = (symbol == 17)
                            ? (reader.take(3, extra) ? 3 + extra : ~std::size_t{0})
                            : (reader.take(7, extra) ? 11 + extra : ~std::size_t{0});
                        if (repeat == ~std::size_t{0}) return false;
                        for (std::size_t n = 0; n < repeat; ++n) {
                            if (i >= total) return false;
                            lengths[i++] = 0;
                        }
                    }
                }
                if (!lit.build(lengths.data(), hlit)) return false;
                if (!dist.build(lengths.data() + hlit, hdist)) return false;
            }
            if (!inflateBlock(reader, lit, dist, out)) return false;
        } else {
            return false;
        }
        if (finalBlock) return true;
    }
}

/* --- CRC32 / Adler32 ---------------------------------------------------- */

inline std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return crc ^ 0xffffffffu;
}

inline std::uint32_t adler32(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint32_t a = 1, b = 0;
    for (std::size_t i = 0; i < size; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

inline void appendBe32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 24));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}

inline void appendChunk(std::vector<std::uint8_t>& out, const char* type,
                        const std::vector<std::uint8_t>& body) {
    appendBe32(out, static_cast<std::uint32_t>(body.size()));
    const std::size_t crcStart = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), body.begin(), body.end());
    appendBe32(out, crc32(out.data() + crcStart, 4 + body.size()));
}

} // namespace detail

/* --- Decode -------------------------------------------------------------- */

inline Image decode(const std::uint8_t* data, std::size_t size) noexcept {
    Image image;
    if (size < 8 || std::memcmp(data, "\x89PNG\r\n\x1a\n", 8) != 0) return image;
    std::uint32_t width{}, height{};
    std::uint8_t bitDepth{}, colorType{}, interlace{};
    std::vector<std::uint8_t> idat;
    std::vector<std::uint8_t> palette;
    std::vector<std::uint8_t> trns;
    bool haveHeader{};
    std::size_t pos = 8;
    while (pos + 12 <= size) {
        const std::uint32_t length = detail::readBe32(data + pos);
        if (pos + 12 + length > size) return Image{};
        const std::uint8_t* type = data + pos + 4;
        const std::uint8_t* body = data + pos + 8;
        if (std::memcmp(type, "IHDR", 4) == 0 && length >= 13) {
            width = detail::readBe32(body);
            height = detail::readBe32(body + 4);
            bitDepth = body[8];
            colorType = body[9];
            interlace = body[12];
            haveHeader = true;
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            palette.assign(body, body + length);
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            trns.assign(body, body + length);
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), body, body + length);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + length;
    }
    if (!haveHeader || bitDepth != 8 || interlace != 0 || width == 0 || height == 0
        || width > 4096 || height > 4096) return Image{};
    std::size_t channels{};
    switch (colorType) {
        case 0: channels = 1; break;
        case 2: channels = 3; break;
        case 3: channels = 1; break;
        case 4: channels = 2; break;
        case 6: channels = 4; break;
        default: return Image{};
    }
    std::vector<std::uint8_t> raw;
    if (!detail::inflate(idat.data(), idat.size(), raw)) return Image{};
    const std::size_t stride = width * channels;
    if (raw.size() < (stride + 1) * height) return Image{};
    std::vector<std::uint8_t> pixels(stride * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t filter = raw[y * (stride + 1)];
        const std::uint8_t* src = raw.data() + y * (stride + 1) + 1;
        std::uint8_t* dst = pixels.data() + y * stride;
        const std::uint8_t* prev = y ? dst - stride : nullptr;
        for (std::size_t i = 0; i < stride; ++i) {
            const int a = i >= channels ? dst[i - channels] : 0;
            const int b = prev ? prev[i] : 0;
            const int c = (prev && i >= channels) ? prev[i - channels] : 0;
            int predictor = 0;
            switch (filter) {
                case 0: predictor = 0; break;
                case 1: predictor = a; break;
                case 2: predictor = b; break;
                case 3: predictor = (a + b) / 2; break;
                case 4: {
                    const int p = a + b - c;
                    const int pa = p > a ? p - a : a - p;
                    const int pb = p > b ? p - b : b - p;
                    const int pc = p > c ? p - c : c - p;
                    predictor = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                    break;
                }
                default: return Image{};
            }
            dst[i] = static_cast<std::uint8_t>(src[i] + predictor);
        }
    }
    image.width = width;
    image.height = height;
    image.rgba.resize(stride * 0 + width * height * 4);
    for (std::size_t i = 0; i < width * height; ++i) {
        const std::uint8_t* p = pixels.data() + i * channels;
        std::uint8_t* outPx = image.rgba.data() + i * 4;
        switch (colorType) {
            case 0: outPx[0] = outPx[1] = outPx[2] = p[0]; outPx[3] = 255; break;
            case 2: outPx[0] = p[0]; outPx[1] = p[1]; outPx[2] = p[2]; outPx[3] = 255; break;
            case 3: {
                const std::size_t idx = p[0] * 3;
                if (idx + 2 >= palette.size()) return Image{};
                outPx[0] = palette[idx]; outPx[1] = palette[idx + 1]; outPx[2] = palette[idx + 2];
                outPx[3] = p[0] < trns.size() ? trns[p[0]] : 255;
                break;
            }
            case 4: outPx[0] = outPx[1] = outPx[2] = p[0]; outPx[3] = p[1]; break;
            case 6: outPx[0] = p[0]; outPx[1] = p[1]; outPx[2] = p[2]; outPx[3] = p[3]; break;
            default: return Image{};
        }
    }
    return image;
}

/* --- Encode (RGBA8, zlib stored blocks) ---------------------------------- */

inline std::vector<std::uint8_t> encode(const Image& image) {
    std::vector<std::uint8_t> out;
    if (!image.valid()) return out;
    out.insert(out.end(), {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a});
    std::vector<std::uint8_t> ihdr;
    detail::appendBe32(ihdr, image.width);
    detail::appendBe32(ihdr, image.height);
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    detail::appendChunk(out, "IHDR", ihdr);

    std::vector<std::uint8_t> raw;
    raw.reserve((image.width * 4 + 1) * image.height);
    for (std::uint32_t y = 0; y < image.height; ++y) {
        raw.push_back(0);
        const std::uint8_t* row = image.rgba.data() + y * image.width * 4;
        raw.insert(raw.end(), row, row + image.width * 4);
    }
    std::vector<std::uint8_t> z{0x78, 0x01};
    std::size_t pos = 0;
    while (pos < raw.size()) {
        const std::size_t block = std::min<std::size_t>(raw.size() - pos, 65535);
        z.push_back(pos + block == raw.size() ? 1 : 0);
        z.push_back(static_cast<std::uint8_t>(block));
        z.push_back(static_cast<std::uint8_t>(block >> 8));
        const auto nlen = static_cast<std::uint16_t>(block ^ 0xffffu);
        z.push_back(static_cast<std::uint8_t>(nlen));
        z.push_back(static_cast<std::uint8_t>(nlen >> 8));
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + block);
        pos += block;
    }
    detail::appendBe32(z, detail::adler32(raw.data(), raw.size()));
    detail::appendChunk(out, "IDAT", z);
    detail::appendChunk(out, "IEND", {});
    return out;
}

} // namespace evenbetter::petpng
