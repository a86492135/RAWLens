// RawLens Desktop • GPL-3.0-only
#pragma once
#include <vector>

namespace af {
// Normalized coordinates with top-left origin in the *displayed* image.
// Point-only records have zero extents. Never substitute the image center.
struct Region { double x,y,w,h; };
using Regions = std::vector<Region>;
}
