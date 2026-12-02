#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <gio/gio.h>
#include <string>
#include <string_view>
#include <vector>

namespace luciole {
  struct PreviewHighlightSpan {
    std::size_t begin, end; // UTF-8 byte offsets in the displayed excerpt.
    std::uint32_t color;    // ANSI index 0 through 7, or a packed opaque RRGGBBAA color.
  };

  // Worker-only. Empty when the optional helper supplies no colors for the excerpt.
  std::vector<PreviewHighlightSpan> highlightPreview(
      std::string_view text, const std::string& filename, std::string_view scheme, GCancellable* cancellable
  );
  bool usesAppPreviewPalette(std::string_view scheme);
  void listPreviewThemesAsync(std::function<void(std::vector<std::string>)> callback);
} // namespace luciole
