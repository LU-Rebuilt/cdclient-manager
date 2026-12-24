#pragma once
// dds_encoder.h — makes DDS files: DXT1, DXT3, DXT5 and uncompressed ones, with or without mip levels.
//
// Needs only lu-assets' DDS types and writer, and nothing of this program, so that it can move there.

#include "microsoft/dds/dds_pixels.h"

#include <span>
#include <vector>

namespace resource_manager {

// The picture in another size: the average of what a pixel covers when it gets smaller, in between
// when it gets larger. see_through: the color of clear pixels does not count. Without it every
// channel is on its own, for textures whose alpha is not transparency.
lu::assets::DdsImage dds_resized(const lu::assets::DdsImage& image, uint32_t width, uint32_t height, bool see_through);

// The picture and its halves, down to 1 x 1.
std::vector<lu::assets::DdsImage> dds_levels(lu::assets::DdsImage top);

// The file, with the header fields nearly all of the client's own ones have. format: its four_cc,
// or the masks and bits of an uncompressed kind (16, 24 or 32). DXT1 has only clear and solid.
// Throws DdsError for other formats and for levels that do not halve.
std::vector<uint8_t> dds_encode(std::span<const lu::assets::DdsImage> levels, const lu::assets::DdsPixelFormat& format);

} // namespace resource_manager
