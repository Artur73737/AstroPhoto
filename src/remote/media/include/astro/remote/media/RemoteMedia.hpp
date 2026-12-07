#pragma once
#include <astro/imaging/preview/photos/PhotoPreview.hpp>
#include <string>
#include <string_view>
namespace astro::remote {
// Bounded JPEG previews; never transmit full-resolution camera files.
std::string previewJpeg(PreviewPixels pixels, int maxEdge = 1024);
std::string cameraJpeg(std::string_view jpeg, const LiveFrame& frame = {}, int maxEdge = 1024);
}  // namespace astro::remote
