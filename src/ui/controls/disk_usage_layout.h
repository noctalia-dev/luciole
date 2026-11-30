#pragma once

#include "fs/disk_usage.h"
#include "render/core/color.h"
#include "ui/palette.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace luciole {
  // Returns a theme-derived fill color for chart segment `colorSlot` at nesting `depth`.
  Color diskUsageSlotColor(const Palette& palette, std::uint8_t colorSlot, std::uint8_t depth);

  struct TreemapRect {
    std::uint32_t nodeIndex = 0;
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
    std::uint8_t depth = 0;
    std::uint8_t colorSlot = 0;
    bool aggregated = false;
    std::uint64_t bytes = 0;
    std::uint32_t aggregatedCount = 0;
  };

  // Computes a squarified treemap of `rootIndex`'s descendants within [0, width] x [0, height].
  std::vector<TreemapRect> computeTreemapLayout(
      const DiskUsageTree& tree, std::uint32_t rootIndex, float width, float height, std::uint8_t maxDepth = 2
  );

  // Returns the deepest rect index containing (x, y), or nullopt.
  std::optional<std::size_t> hitTestTreemap(std::span<const TreemapRect> rects, float x, float y);

  struct SunburstSector {
    std::uint32_t nodeIndex = 0;
    float startAngle = 0.0F;
    float sweepAngle = 0.0F;
    float innerRadius = 0.0F;
    float outerRadius = 0.0F;
    std::uint8_t depth = 0;
    std::uint8_t colorSlot = 0;
  };

  struct SunburstLayout {
    float centerX = 0.0F;
    float centerY = 0.0F;
    float hubRadius = 0.0F;
    float maxRadius = 0.0F;
    std::vector<SunburstSector> sectors;
  };

  // Computes a concentric-ring sunburst centered in [0, width] x [0, height].
  // Angles are in radians clockwise from 12 o'clock, in [0, 2*pi).
  SunburstLayout computeSunburstLayout(
      const DiskUsageTree& tree, std::uint32_t rootIndex, float width, float height, std::uint8_t maxDepth = 5
  );

  struct SunburstHit {
    bool inHub = false;
    std::optional<std::size_t> sectorIndex;
  };

  SunburstHit hitTestSunburst(const SunburstLayout& layout, float x, float y);
} // namespace luciole
