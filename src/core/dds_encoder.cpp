#include "dds_encoder.h"

#include "microsoft/dds/dds_writer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <thread>
#include <utility>

namespace resource_manager {

using namespace lu::assets;

namespace {

// ---- another size -----------------------------------------------------------

struct Share { size_t from; float part; };

// For every new pixel of a row or column: which old ones it is made of.
std::vector<std::vector<Share>> shares(uint32_t from, uint32_t to) {
    std::vector<std::vector<Share>> out(to);
    const double step = static_cast<double>(from) / to;
    for (uint32_t i = 0; i < to; ++i) {
        if (step > 1) {
            const double start = i * step, end = std::min<double>((i + 1) * step, from);
            for (auto k = static_cast<size_t>(start); k < end && k < from; ++k)
                if (const double part = std::min<double>(end, static_cast<double>(k) + 1) - std::max(start, static_cast<double>(k)); part > 1e-9)
                    out[i].push_back({k, static_cast<float>(part / step)});
        } else {
            const double at = std::clamp((i + 0.5) * step - 0.5, 0.0, static_cast<double>(from - 1));
            const auto low = static_cast<size_t>(at);
            const auto part = static_cast<float>(at - static_cast<double>(low));
            out[i].push_back({low, 1 - part});
            if (part > 0) out[i].push_back({low + 1, part});
        }
    }
    return out;
}

uint8_t byte(float v) { return static_cast<uint8_t>(std::clamp(std::lround(v), 0L, 255L)); }

// ---- colors of a block ------------------------------------------------------

using Color = std::array<int, 3>;
using Ends = std::array<int, 6>;  // red, green, blue of both ends, in 5, 6 and 5 bits
constexpr std::array<int, 6> kTop = {31, 63, 31, 31, 63, 31};

int widened(int v, int channel) { return channel % 3 == 1 ? v << 2 | v >> 4 : v << 3 | v >> 2; }

struct Block {
    std::array<Color, 16> color;
    std::array<bool, 16> clear{};  // DXT1 only
    bool three = false;            // two ends, one color between them, and clear
};

struct Fit {
    Ends ends{};
    std::array<uint8_t, 16> index{};
    int error = std::numeric_limits<int>::max();
};

// limit: one with a larger error is of no use, and is not finished.
Fit fitted(const Block& b, const Ends& ends, int limit = std::numeric_limits<int>::max()) {
    std::array<Color, 4> palette{};
    for (int c = 0; c < 3; ++c) {
        const int a = widened(ends[c], c), z = widened(ends[c + 3], c);
        palette[0][c] = a;
        palette[1][c] = z;
        palette[2][c] = b.three ? (a + z) / 2 : (2 * a + z) / 3;
        palette[3][c] = b.three ? 0 : (a + 2 * z) / 3;
    }
    Fit out{ends, {}, 0};
    for (size_t i = 0; i < 16 && out.error < limit; ++i) {
        if (b.clear[i]) {
            out.index[i] = 3;
            continue;
        }
        int best = std::numeric_limits<int>::max();
        for (uint8_t k = 0; k < (b.three ? 3 : 4); ++k) {
            int d = 0;
            for (int c = 0; c < 3; ++c) d += (palette[k][c] - b.color[i][c]) * (palette[k][c] - b.color[i][c]);
            if (d < best) {
                best = d;
                out.index[i] = k;
            }
        }
        out.error += best;
    }
    return out;
}

Ends rounded(const std::array<float, 6>& v) {
    Ends out;
    for (size_t c = 0; c < 6; ++c) out[c] = std::clamp(static_cast<int>(std::lround(v[c] * static_cast<float>(kTop[c]) / 255)), 0, kTop[c]);
    return out;
}

// The best ends for these indexes, by least squares.
std::optional<Ends> solved(const Block& b, const std::array<uint8_t, 16>& index) {
    const std::array<float, 4> first = {1, 0, b.three ? 0.5f : 2 / 3.f, 1 / 3.f};
    float aa = 0, bb = 0, ab = 0;
    std::array<float, 3> ax{}, bx{};
    for (size_t i = 0; i < 16; ++i) {
        if (b.clear[i]) continue;
        const float w = first[index[i]], v = 1 - w;
        aa += w * w;
        bb += v * v;
        ab += w * v;
        for (size_t c = 0; c < 3; ++c) {
            ax[c] += w * static_cast<float>(b.color[i][c]);
            bx[c] += v * static_cast<float>(b.color[i][c]);
        }
    }
    const float d = aa * bb - ab * ab;
    if (std::abs(d) < 1e-4f) return {};
    std::array<float, 6> out;
    for (size_t c = 0; c < 3; ++c) {
        out[c] = (ax[c] * bb - bx[c] * ab) / d;
        out[c + 3] = (bx[c] * aa - ax[c] * ab) / d;
    }
    return rounded(out);
}

// The ends of the line through the colors along which they differ most.
Ends along(const Block& b) {
    std::array<float, 3> middle{};
    float n = 0;
    for (size_t i = 0; i < 16; ++i) {
        if (b.clear[i]) continue;
        ++n;
        for (size_t c = 0; c < 3; ++c) middle[c] += static_cast<float>(b.color[i][c]);
    }
    if (n == 0) return {};
    for (float& m : middle) m /= n;
    std::array<std::array<float, 3>, 3> spread{};
    for (size_t i = 0; i < 16; ++i)
        for (size_t c = 0; c < 3 && !b.clear[i]; ++c)
            for (size_t e = 0; e < 3; ++e)
                spread[c][e] += (static_cast<float>(b.color[i][c]) - middle[c]) * (static_cast<float>(b.color[i][e]) - middle[e]);
    // Start with the channel that differs most: a fixed start can be at a right angle to the line
    size_t most = 0;
    for (size_t c = 1; c < 3; ++c) if (spread[c][c] > spread[most][most]) most = c;
    std::array<float, 3> line = spread[most];
    for (int turn = 0; turn < 8; ++turn) {
        std::array<float, 3> next{};
        for (size_t c = 0; c < 3; ++c)
            for (size_t e = 0; e < 3; ++e) next[c] += spread[c][e] * line[e];
        const float size = std::max({std::abs(next[0]), std::abs(next[1]), std::abs(next[2])});
        if (size < 1e-6f) break;
        for (size_t c = 0; c < 3; ++c) line[c] = next[c] / size;
    }
    const float length = line[0] * line[0] + line[1] * line[1] + line[2] * line[2];
    float low = 0, high = 0;
    for (size_t i = 0; i < 16 && length > 1e-6f; ++i) {
        if (b.clear[i]) continue;
        float t = 0;
        for (size_t c = 0; c < 3; ++c) t += (static_cast<float>(b.color[i][c]) - middle[c]) * line[c];
        low = std::min(low, t / length);
        high = std::max(high, t / length);
    }
    std::array<float, 6> out;
    for (size_t c = 0; c < 3; ++c) {
        out[c] = std::clamp(middle[c] + high * line[c], 0.f, 255.f);
        out[c + 3] = std::clamp(middle[c] + low * line[c], 0.f, 255.f);
    }
    return rounded(out);
}

void put16(uint8_t* to, int v) {
    to[0] = static_cast<uint8_t>(v & 255);
    to[1] = static_cast<uint8_t>(v >> 8);
}

void write_colors(const Block& b, uint8_t* to) {
    Fit best = fitted(b, along(b));
    for (int turn = 0; turn < 4 && best.error > 0; ++turn) {
        const auto ends = solved(b, best.index);
        if (!ends || *ends == best.ends) break;
        const Fit next = fitted(b, *ends, best.error);
        if (next.error >= best.error) break;
        best = next;
    }
    // One step in one channel, or in both ends of it, as long as that helps
    for (bool better = true; better && best.error > 0;) {
        better = false;
        for (size_t c = 0; c < 9; ++c)
            for (int by : {-1, 1}) {
                Ends ends = best.ends;
                if (c < 6) ends[c] += by;
                else {
                    ends[c - 6] += by;
                    ends[c - 3] -= by;
                }
                bool fits = true;
                for (size_t k = 0; k < 6; ++k) fits &= ends[k] >= 0 && ends[k] <= kTop[k];
                if (!fits) continue;
                if (const Fit next = fitted(b, ends, best.error); next.error < best.error) {
                    best = next;
                    better = true;
                }
            }
    }
    int first = best.ends[0] << 11 | best.ends[1] << 5 | best.ends[2], second = best.ends[3] << 11 | best.ends[4] << 5 | best.ends[5];
    // Which end is the larger number tells the two modes of DXT1 apart
    if (b.three ? first > second : first < second) {
        std::swap(first, second);
        for (uint8_t& i : best.index)
            if (i < 2 || !b.three) i ^= 1;
    } else if (first == second && !b.three) {
        best.index.fill(0);
    }
    put16(to, first);
    put16(to + 2, second);
    uint32_t bits = 0;
    for (size_t i = 0; i < 16; ++i) bits |= static_cast<uint32_t>(best.index[i]) << (2 * i);
    put16(to + 4, static_cast<int>(bits & 0xffff));
    put16(to + 6, static_cast<int>(bits >> 16));
}

// ---- alpha of a DXT5 block --------------------------------------------------

struct AlphaFit {
    int a = 0, z = 0;
    std::array<uint8_t, 16> index{};
    int error = std::numeric_limits<int>::max();
};

AlphaFit fitted(const std::array<int, 16>& alpha, int a, int z) {
    std::array<int, 8> palette{a, z};
    if (a > z) {
        for (int i = 1; i < 7; ++i) palette[static_cast<size_t>(i) + 1] = ((7 - i) * a + i * z) / 7;
    } else {
        for (int i = 1; i < 5; ++i) palette[static_cast<size_t>(i) + 1] = ((5 - i) * a + i * z) / 5;
        palette[6] = 0;
        palette[7] = 255;
    }
    AlphaFit out{a, z, {}, 0};
    for (size_t i = 0; i < 16; ++i) {
        int best = std::numeric_limits<int>::max();
        for (uint8_t k = 0; k < 8; ++k)
            if (const int d = (palette[k] - alpha[i]) * (palette[k] - alpha[i]); d < best) {
                best = d;
                out.index[i] = k;
            }
        // What is quite clear or quite solid stays so
        out.error += alpha[i] == 0 || alpha[i] == 255 ? best * 16 : best;
    }
    return out;
}

void write_alpha(const std::array<int, 16>& alpha, uint8_t* to) {
    const auto [low, high] = std::minmax_element(alpha.begin(), alpha.end());
    int inner_low = 255, inner_high = 0;  // without 0 and 255, which the second mode has anyway
    for (int a : alpha)
        if (a > 0 && a < 255) {
            inner_low = std::min(inner_low, a);
            inner_high = std::max(inner_high, a);
        }
    AlphaFit best = fitted(alpha, *low, *low);
    auto look = [&](int a, int z) {
        if (best.error == 0 || a < 0 || z < 0 || a > 255 || z > 255) return;
        if (const AlphaFit next = fitted(alpha, a, z); next.error < best.error) best = next;
    };
    for (int up = 0; up < 5; ++up)
        for (int down = 0; down < 5; ++down) {
            if (*high - down > *low + up) look(*high - down, *low + up);
            if (inner_low <= inner_high && inner_low + up <= inner_high - down) look(inner_low + up, inner_high - down);
        }
    to[0] = static_cast<uint8_t>(best.a);
    to[1] = static_cast<uint8_t>(best.z);
    uint64_t bits = 0;
    for (size_t i = 0; i < 16; ++i) bits |= static_cast<uint64_t>(best.index[i]) << (3 * i);
    for (size_t i = 0; i < 6; ++i) to[2 + i] = static_cast<uint8_t>(bits >> (8 * i));
}

// Rows of blocks from `begin` to before `end`; to: where the first row of the picture goes.
void write_rows(const DdsImage& image, uint32_t four_cc, uint32_t begin, uint32_t end, uint8_t* to) {
    const size_t size = four_cc == FOURCC_DXT1 ? 8 : 16, across = (size_t{image.width} + 3) / 4;
    for (uint32_t row = begin; row < end; ++row)
        for (uint32_t column = 0; column < across; ++column) {
            Block b;
            std::array<int, 16> alpha{};
            for (uint32_t i = 0; i < 16; ++i) {  // past the edge: the last pixel again
                const size_t at = (size_t{std::min(row * 4 + i / 4, image.height - 1)} * image.width + std::min(column * 4 + i % 4, image.width - 1)) * 4;
                for (size_t c = 0; c < 3; ++c) b.color[i][c] = image.rgba[at + c];
                alpha[i] = image.rgba[at + 3];
                if (four_cc == FOURCC_DXT1 && alpha[i] < 128) b.clear[i] = b.three = true;
            }
            uint8_t* block = to + (row * across + column) * size;
            if (four_cc == FOURCC_DXT3)
                for (size_t i = 0; i < 16; ++i) block[i / 2] |= static_cast<uint8_t>((alpha[i] + 8) / 17 << (i % 2 * 4));
            else if (four_cc == FOURCC_DXT5)
                write_alpha(alpha, block);
            write_colors(b, block + size - 8);
        }
}

void write_blocks(const DdsImage& image, uint32_t four_cc, std::vector<uint8_t>& out) {
    const uint32_t across = (image.width + 3) / 4, down = (image.height + 3) / 4;
    const size_t start = out.size();
    out.resize(start + size_t{across} * down * (four_cc == FOURCC_DXT1 ? 8 : 16));
    // Large ones take seconds: several rows at once
    const uint32_t parts = size_t{across} * down < 4096 ? 1 : std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    std::vector<std::thread> others;
    for (uint32_t p = 1; p < parts; ++p)
        others.emplace_back(write_rows, std::cref(image), four_cc, down * p / parts, down * (p + 1) / parts, &out[start]);
    write_rows(image, four_cc, 0, down / parts, &out[start]);
    for (auto& t : others) t.join();
}

void write_plain(const DdsImage& image, const DdsPixelFormat& f, std::vector<uint8_t>& out) {
    const std::array<uint32_t, 4> masks = {f.r_bit_mask, f.g_bit_mask, f.b_bit_mask, f.flags & DDPF_ALPHAPIXELS ? f.a_bit_mask : 0};
    for (size_t i = 0; i < image.rgba.size(); i += 4) {
        uint32_t pixel = 0;
        for (size_t c = 0; c < 4; ++c) {
            if (!masks[c]) continue;
            const int shift = std::countr_zero(masks[c]);
            const uint64_t top = masks[c] >> shift;
            pixel |= static_cast<uint32_t>((image.rgba[i + c] * top + 127) / 255) << shift;
        }
        for (uint32_t k = 0; k < f.rgb_bit_count; k += 8) out.push_back(static_cast<uint8_t>(pixel >> k));
    }
}

} // namespace

DdsImage dds_resized(const DdsImage& image, uint32_t width, uint32_t height, bool see_through) {
    if (!image.width || !image.height || !width || !height || image.rgba.size() != size_t{image.width} * image.height * 4)
        throw DdsError("DDS: an empty picture has no other size");
    if (width == image.width && height == image.height) return image;
    const auto across = shares(image.width, width), down = shares(image.height, height);
    // First the rows, then the columns
    std::vector<float> narrow(size_t{width} * image.height * 4);
    for (size_t y = 0; y < image.height; ++y)
        for (size_t x = 0; x < width; ++x)
            for (const Share& s : across[x]) {
                const uint8_t* p = &image.rgba[(y * image.width + s.from) * 4];
                const float weight = s.part * (see_through ? static_cast<float>(p[3]) / 255 : 1);
                float* to = &narrow[(y * width + x) * 4];
                for (size_t c = 0; c < 3; ++c) to[c] += weight * p[c];
                to[3] += s.part * p[3];
            }
    DdsImage out{width, height, std::vector<uint8_t>(size_t{width} * height * 4)};
    for (size_t y = 0; y < height; ++y)
        for (size_t x = 0; x < width; ++x) {
            std::array<float, 4> sum{};
            for (const Share& s : down[y])
                for (size_t c = 0; c < 4; ++c) sum[c] += s.part * narrow[(s.from * width + x) * 4 + c];
            const float solid = see_through ? sum[3] / 255 : 1;
            uint8_t* to = &out.rgba[(y * width + x) * 4];
            for (size_t c = 0; c < 3; ++c) to[c] = solid > 0 ? byte(sum[c] / solid) : 0;
            to[3] = byte(sum[3]);
        }
    return out;
}

std::vector<DdsImage> dds_levels(DdsImage top) {
    std::vector<DdsImage> out;
    out.push_back(std::move(top));
    while (out.back().width > 1 || out.back().height > 1) {
        const DdsImage& last = out.back();
        out.push_back(dds_resized(last, std::max(1u, last.width / 2), std::max(1u, last.height / 2), false));
    }
    return out;
}

std::vector<uint8_t> dds_encode(std::span<const DdsImage> levels, const DdsPixelFormat& format) {
    const bool packed = format.flags & DDPF_FOURCC;
    if (packed ? format.four_cc != FOURCC_DXT1 && format.four_cc != FOURCC_DXT3 && format.four_cc != FOURCC_DXT5
               : !(format.flags & DDPF_RGB) || (format.rgb_bit_count != 16 && format.rgb_bit_count != 24 && format.rgb_bit_count != 32))
        throw DdsError("DDS: this format cannot be written");
    if (levels.empty()) throw DdsError("DDS: no picture");
    std::vector<uint8_t> body;
    size_t first = 0;
    for (size_t i = 0; i < levels.size(); ++i) {
        const DdsImage& l = levels[i];
        if (!l.width || !l.height || l.rgba.size() != size_t{l.width} * l.height * 4 ||
            (i && (l.width != std::max(1u, levels[i - 1].width / 2) || l.height != std::max(1u, levels[i - 1].height / 2))))
            throw DdsError("DDS: the levels do not fit each other");
        if (packed) write_blocks(l, format.four_cc, body);
        else write_plain(l, format, body);
        if (!i) first = body.size();
    }
    DdsFile dds{};
    dds.header.size = 124;
    dds.header.flags = 0x81007;  // caps, height, width, pixel format, size of the first level
    dds.header.height = levels[0].height;
    dds.header.width = levels[0].width;
    dds.header.pitch_or_linear_size = static_cast<uint32_t>(first);
    dds.header.pixel_format = format;
    dds.header.pixel_format.size = 32;
    dds.header.caps = 0x1000;  // texture
    if (levels.size() > 1) {
        dds.header.flags |= DDSD_MIPMAPCOUNT;
        dds.header.mip_map_count = static_cast<uint32_t>(levels.size());
        dds.header.caps = 0x401008;  // and mip levels
    }
    return dds_write(dds, body);
}

} // namespace resource_manager
