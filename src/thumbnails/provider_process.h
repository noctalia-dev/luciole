#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <gio/gio.h>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace luciole {
  // Private writable memory per helper. This, not a pixel count, bounds how large a source image can be decoded.
  inline constexpr std::uint64_t kProviderMemoryBytes = 768U * 1024U * 1024U;
  // Worker-only execution with CPU, memory, time and file limits. A supplied input becomes descriptor 3.
  // Optional stdout capture duplicates the supplied descriptor; the caller retains ownership.
  std::expected<void, std::string> runProviderProcess(
      std::vector<std::string> args, int input, GCancellable* cancellable, std::uint64_t fileBytes = 8U * 1024U * 1024U,
      unsigned maxCpus = 0, int output = -1, std::chrono::milliseconds timeout = std::chrono::seconds(8),
      std::span<const std::pair<const char*, const char*>> environment = {}
  );
} // namespace luciole
