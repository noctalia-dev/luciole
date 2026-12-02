#include "thumbnails/preview_highlight.h"

#include "fs/gio_interop.h"
#include "fs/posix_fd.h"
#include "thumbnails/provider_process.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <memory>
#include <optional>
#include <ranges>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
  constexpr std::size_t kOutputLimit = 128U * 1024U;

  using Themes = std::vector<std::string>;

  std::uint32_t rgb(unsigned red, unsigned green, unsigned blue) {
    return (red << 24U) | (green << 16U) | (blue << 8U) | 0xffU;
  }

  std::uint32_t terminalColor(unsigned index) {
    if (index < 16) {
      return index % 8;
    }
    if (index >= 232) {
      const auto level = 8U + (index - 232U) * 10U;
      return rgb(level, level, level);
    }
    const auto cube = index - 16U;
    const auto channel = [](unsigned value) { return value == 0 ? 0U : 55U + 40U * value; };
    return rgb(channel(cube / 36), channel(cube / 6 % 6), channel(cube % 6));
  }

  std::optional<unsigned> nextStyleValue(std::string_view& params) {
    const auto separator = params.find(';');
    const auto code = params.substr(0, separator);
    unsigned value = 0;
    const auto [end, error] = std::from_chars(code.data(), code.data() + code.size(), value);
    if (error != std::errc{} || end != code.data() + code.size() || value > 255) {
      return std::nullopt;
    }
    params.remove_prefix(code.size() + (separator != std::string_view::npos));
    return value;
  }

  // Keep foreground colors alone. Every non-SGR byte must match the original excerpt.
  bool parseStyle(std::string_view params, std::optional<std::uint32_t>& color) {
    if (params.empty()) {
      color.reset();
    }
    while (!params.empty()) {
      const auto value = nextStyleValue(params);
      if (!value) {
        return false;
      }
      if (*value == 0 || *value == 39) {
        color.reset();
      } else if ((*value >= 30 && *value <= 37) || (*value >= 90 && *value <= 97)) {
        color = *value % 10;
      } else if (*value == 38) {
        const auto format = nextStyleValue(params);
        const auto first = nextStyleValue(params);
        if (format == 5 && first) {
          color = terminalColor(*first);
        } else if (format == 2 && first) {
          const auto green = nextStyleValue(params);
          const auto blue = nextStyleValue(params);
          if (!green || !blue) {
            return false;
          }
          color = rgb(*first, *green, *blue);
        } else {
          return false;
        }
      } else if (*value != 1 && *value != 3 && *value != 4 && *value != 22 && *value != 23 && *value != 24) {
        return false;
      }
    }
    return true;
  }

  std::vector<luciole::PreviewHighlightSpan> highlightSpans(std::string_view text, std::string_view output) {
    std::vector<luciole::PreviewHighlightSpan> spans;
    std::optional<std::uint32_t> color;
    std::size_t offset = 0;
    while (!output.empty()) {
      if (output.starts_with("\x1b[")) {
        const auto end = output.find('m', 2);
        if (end == std::string_view::npos || !parseStyle(output.substr(2, end - 2), color)) {
          return {};
        }
        output.remove_prefix(end + 1);
        continue;
      }
      const auto chunk = output.substr(0, output.find('\x1b'));
      if (chunk.empty() || !text.substr(offset).starts_with(chunk)) {
        return {};
      }
      const auto end = offset + chunk.size();
      // Pango attribute boundaries must not split a UTF-8 code point.
      if (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U) {
        return {};
      }
      if (color) {
        if (!spans.empty() && spans.back().end == offset && spans.back().color == *color) {
          spans.back().end = end;
        } else {
          spans.push_back({offset, end, *color});
        }
      }
      offset = end;
      output.remove_prefix(chunk.size());
    }
    if (offset != text.size()) {
      return {};
    }
    return spans;
  }
  luciole::GString findBat() {
    luciole::GString bat(g_find_program_in_path("bat"));
    if (!bat) {
      bat.reset(g_find_program_in_path("batcat"));
    }
    return bat;
  }

  std::string batOutput(std::vector<std::string> args, int input, GCancellable* cancellable) {
    const luciole::Fd output(::memfd_create("luciole-bat-output", MFD_CLOEXEC));
    constexpr std::array environment{std::pair{"COLORTERM", "truecolor"}};
    if (!output.valid()
        || !luciole::runProviderProcess(
            std::move(args), input, cancellable, kOutputLimit, 0, output.get(), std::chrono::milliseconds(250),
            environment
        )) {
      return {};
    }
    struct stat info{};
    if (::fstat(output.get(), &info) < 0 || info.st_size <= 0 || info.st_size > static_cast<off_t>(kOutputLimit)) {
      return {};
    }
    std::string result(static_cast<std::size_t>(info.st_size), '\0');
    if (::pread(output.get(), result.data(), result.size(), 0) != info.st_size) {
      return {};
    }
    return result;
  }

  Themes listThemes(const char* bat, GCancellable* cancellable) {
    const auto output = batOutput(
        {bat, "--no-config", "--no-custom-assets", "--color=never", "--paging=never", "--list-themes"}, -1, cancellable
    );
    Themes themes;
    for (const auto line : std::string_view(output) | std::views::split('\n')) {
      const std::string_view name(line);
      if (!name.empty()
          && name.size() <= 128
          && g_utf8_validate(name.data(), static_cast<gssize>(name.size()), nullptr)
          && std::ranges::none_of(name, [](unsigned char ch) { return ch < 32 || ch == 127; })) {
        themes.emplace_back(name);
      }
    }
    std::ranges::sort(themes);
    const auto duplicates = std::ranges::unique(themes);
    themes.erase(duplicates.begin(), duplicates.end());
    return themes;
  }
} // namespace

bool luciole::usesAppPreviewPalette(std::string_view scheme) {
  return scheme == "auto" || scheme == "dark" || scheme == "light";
}

void luciole::listPreviewThemesAsync(std::function<void(std::vector<std::string>)> callback) {
  using Callback = decltype(callback);
  const GioPtr<GTask> task(g_task_new(
      nullptr, nullptr,
      [](GObject*, GAsyncResult* result, gpointer) {
        auto* task = G_TASK(result);
        auto& complete = *static_cast<Callback*>(g_task_get_task_data(task));
        const std::unique_ptr<Themes> themes(static_cast<Themes*>(g_task_propagate_pointer(task, nullptr)));
        complete(themes ? std::move(*themes) : Themes{});
      },
      nullptr
  ));
  g_task_set_task_data(task.get(), new Callback(std::move(callback)), [](gpointer p) {
    delete static_cast<Callback*>(p);
  });
  g_task_run_in_thread(task.get(), [](GTask* task, gpointer, gpointer, GCancellable* cancellable) {
    const auto bat = findBat();
    auto themes = std::make_unique<Themes>(bat ? listThemes(bat.get(), cancellable) : Themes{});
    g_task_return_pointer(task, themes.release(), [](gpointer p) { delete static_cast<Themes*>(p); });
  });
}

std::vector<luciole::PreviewHighlightSpan> luciole::highlightPreview(
    std::string_view text, const std::string& filename, std::string_view scheme, GCancellable* cancellable
) {
  if (text.empty() || g_cancellable_is_cancelled(cancellable)) {
    return {};
  }
  const auto bat = findBat();
  if (!bat) {
    return {};
  }
  const Fd input(::memfd_create("luciole-preview-text", MFD_CLOEXEC));
  if (!input.valid() || ::pwrite(input.get(), text.data(), text.size(), 0) != static_cast<ssize_t>(text.size())) {
    return {};
  }
  const auto theme = !usesAppPreviewPalette(scheme) && std::ranges::contains(listThemes(bat.get(), cancellable), scheme)
      ? scheme
      : "ansi";
  return highlightSpans(
      text,
      batOutput(
          {bat.get(), "--no-config", "--no-custom-assets", "--style=plain", "--color=always", "--paging=never",
           "--wrap=never", "--theme=" + std::string(theme), "--file-name=" + filename, "--", "/proc/self/fd/3"},
          input.get(), cancellable
      )
  );
}
