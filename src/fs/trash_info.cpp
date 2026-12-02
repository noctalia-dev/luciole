#include "fs/trash_info.h"

#include "fs/atomic_file.h"
#include "fs/cancel_token.h"
#include "fs/filename.h"
#include "fs/gio_interop.h"
#include "fs/xdg_dirs.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

luciole::TrashInfo luciole::readTrashInfo(GFileInfo* info) {
  TrashInfo result;
  if (g_file_info_get_attribute_type(info, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH) == G_FILE_ATTRIBUTE_TYPE_BYTE_STRING) {
    const char* path = g_file_info_get_attribute_byte_string(info, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH);
    if (path != nullptr && g_path_is_absolute(path)) {
      result.original = Location::fromPath(path);
    }
  }
  if (g_file_info_get_attribute_type(info, G_FILE_ATTRIBUTE_TRASH_DELETION_DATE) == G_FILE_ATTRIBUTE_TYPE_STRING) {
    const char* date = g_file_info_get_attribute_string(info, G_FILE_ATTRIBUTE_TRASH_DELETION_DATE);
    if (date != nullptr && *date != '\0') {
      const GString valid(g_utf8_make_valid(date, -1));
      result.deletionDate = valid.get();
    }
  }
  return result;
}
std::string luciole::trashOriginalParentText(const TrashInfo& info) {
  if (!info.original) {
    return {};
  }
  const auto parent = info.original->parent();
  const auto path = parent ? parent->nativePath() : std::nullopt;
  return path ? filenameDisplayText(*path) : "";
}

namespace {
  bool scanAcceptsTrashName(std::string_view name) {
    return name == ".Trash-" + std::to_string(static_cast<unsigned long>(::geteuid()));
  }
  bool isTrashDirectoryName(std::string_view name) {
    if (name == ".Trash") {
      return true;
    }
    static constexpr std::string_view prefix = ".Trash-";
    if (!name.starts_with(prefix) || name.size() == prefix.size()) {
      return false;
    }
    return std::ranges::all_of(name.substr(prefix.size()), [](char c) { return c >= '0' && c <= '9'; });
  }
  // The URI path, for boundary checks that must not touch provider vfuncs during listings.
  std::optional<std::string> uriPath(const luciole::Location& location) {
    const std::unique_ptr<GUri, void (*)(GUri*)> uri(
        g_uri_parse(location.uri().c_str(), G_URI_FLAGS_NONE, nullptr), &g_uri_unref
    );
    const char* path = uri ? g_uri_get_path(uri.get()) : nullptr;
    if (path == nullptr) {
      return std::nullopt;
    }
    return std::optional<std::string>(path);
  }
  // The last path segment, trailing slash trimmed.
  std::string_view uriLeaf(std::string_view path) {
    if (path.size() > 1 && path.ends_with('/')) {
      path.remove_suffix(1);
    }
    const auto slash = path.find_last_of('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
  }
} // namespace

std::optional<luciole::PhysicalTrashFolders> luciole::physicalTrashFolders(const Location& folder) {
  const auto path = uriPath(folder);
  if (!path) {
    return std::nullopt;
  }
  std::string_view rest{*path};
  if (rest.size() > 1 && rest.ends_with('/')) {
    rest.remove_suffix(1);
  }
  if (!rest.ends_with("/files")) {
    return std::nullopt;
  }
  rest.remove_suffix(std::string_view("/files").size());
  if (!isTrashDirectoryName(uriLeaf(rest))) {
    return std::nullopt;
  }
  std::string trashUri = folder.uri();
  if (trashUri.size() > 1 && trashUri.ends_with('/')) {
    trashUri.pop_back();
  }
  trashUri.resize(trashUri.size() - std::string_view("/files").size());
  const auto trashDir = Location::fromUri(trashUri);
  return PhysicalTrashFolders{.infoDir = trashDir.child("info"), .trashDir = trashDir};
}

bool luciole::isPhysicalTrashItem(const Location& location) {
  const auto parent = location.parent();
  return parent && physicalTrashFolders(*parent).has_value();
}

void luciole::removePhysicalTrashInfo(const Location& source) {
  const auto parent = source.parent();
  if (!parent) {
    return;
  }
  const auto dirs = physicalTrashFolders(*parent);
  if (!dirs) {
    return;
  }
  const auto name = source.basename();
  if (!name || name->empty()) {
    return;
  }
  GError* raw = nullptr;
  g_file_delete(gioFile(dirs->infoDir.child(*name + ".trashinfo")).get(), nullptr, &raw);
  g_clear_error(&raw);
}

std::optional<luciole::TrashInfo>
luciole::readPhysicalTrashInfo(const PhysicalTrashFolders& folders, const std::string& name) {
  char* rawContents = nullptr;
  gsize length = 0;
  if (!g_file_load_contents(
          gioFile(folders.infoDir.child(name + ".trashinfo")).get(), nullptr, &rawContents, &length, nullptr, nullptr
      )) {
    return std::nullopt;
  }
  const std::unique_ptr<char, void (*)(void*)> contents(rawContents, &g_free);
  const std::string_view text(rawContents, length);
  const auto parent = folders.trashDir.parent();
  TrashInfo result;
  bool hasOriginal = false;
  for (std::size_t start = 0; start < text.size() && (!hasOriginal || !result.deletionDate);) {
    const auto end = text.find('\n', start);
    const std::string_view line =
        text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
    start = end == std::string_view::npos ? text.size() : end + 1;
    if (!hasOriginal && line.starts_with("Path=")) {
      const GString unescaped(g_uri_unescape_string(std::string(line.substr(std::strlen("Path="))).c_str(), nullptr));
      if (unescaped && parent && g_utf8_validate(unescaped.get(), -1, nullptr)) {
        result.original = parent->resolve(unescaped.get());
        hasOriginal = true;
      }
    } else if (!result.deletionDate && line.starts_with("DeletionDate=")) {
      const std::string_view value = line.substr(std::strlen("DeletionDate="));
      if (!value.empty()) {
        result.deletionDate = std::string(value);
      }
    }
  }
  if (!hasOriginal) {
    return std::nullopt;
  }
  return result;
}

// Luciole remembers where it staged a .Trash-<uid>; the Trash view and Empty Trash read this
// registry instead of scanning mounts, so a staged folder is listed exactly where it was written.
namespace {
  std::filesystem::path trashRegistryPath() { return luciole::stateHome() / "luciole" / "trash_roots"; }

  std::optional<luciole::Location> parseTrashRootLine(std::string_view line) {
    if (line.empty()) {
      return std::nullopt;
    }
    if (line.contains("://")) {
      return luciole::Location::fromUri(std::string(line));
    }
    return luciole::Location::fromPath(std::string(line));
  }

  std::string trashRootLeaf(const luciole::Location& location) {
    if (const auto path = location.nativePath()) {
      const auto slash = path->find_last_of('/');
      return slash == std::string::npos ? *path : path->substr(slash + 1);
    }
    const auto path = uriPath(location);
    if (!path) {
      return {};
    }
    return std::string(uriLeaf(*path));
  }

  std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < text.size()) {
      const auto end = text.find('\n', start);
      lines.push_back(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }
    return lines;
  }
} // namespace

void luciole::registerTrashRoot(const std::string& pathOrUri) {
  if (pathOrUri.empty()) {
    return;
  }
  std::error_code ec;
  std::filesystem::create_directories(trashRegistryPath().parent_path(), ec);
  (void)updateTextFileAtomic(
      trashRegistryPath(),
      [&pathOrUri](const std::optional<std::string>& existing)
          -> std::expected<std::optional<std::string>, std::string> {
        const std::string text = existing.value_or(std::string{});
        for (const auto& line : splitLines(text)) {
          if (line == pathOrUri) {
            return std::optional<std::string>{};
          }
        }
        std::string updated = text;
        if (!updated.empty() && !updated.ends_with('\n')) {
          updated += '\n';
        }
        updated += pathOrUri;
        updated += '\n';
        return updated;
      }
  );
}

std::vector<luciole::Location> luciole::registeredTrashFolders(const CancelToken& token) {
  // LUCIOLE_TRASH_BOUNDARY: "off" disables the registry; "roots:a:b" lists exactly those fixture
  // folders (paths or URIs) instead of reading the registry file.
  const char* setting = std::getenv("LUCIOLE_TRASH_BOUNDARY");
  const std::string_view value = setting != nullptr ? std::string_view(setting) : std::string_view();
  if (value == "off") {
    return {};
  }
  std::vector<std::string> lines;
  if (value.starts_with("roots:")) {
    std::string_view roots = value.substr(std::strlen("roots:"));
    while (!roots.empty()) {
      const auto sep = roots.find(':');
      const auto part = roots.substr(0, sep);
      if (!part.empty()) {
        lines.emplace_back(part);
      }
      if (sep == std::string_view::npos) {
        break;
      }
      roots.remove_prefix(sep + 1);
    }
  } else if (const auto contents = readPrivateTextFile(trashRegistryPath()); contents && contents->has_value()) {
    lines = splitLines(contents->value());
  }
  std::vector<Location> found;
  std::vector<std::string> survivors;
  std::set<std::pair<std::uint64_t, std::uint64_t>> seenFolders;
  std::set<std::string> seenUris;
  for (const auto& line : lines) {
    if (token.cancelled()) {
      break;
    }
    const auto location = parseTrashRootLine(line);
    if (!location || !scanAcceptsTrashName(trashRootLeaf(*location))) {
      continue;
    }
    if (const auto path = location->nativePath(); path) {
      // Vanished or planted entries are pruned; an offline network share stays registered.
      struct stat st{};
      if (::stat(path->c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != ::geteuid()) {
        continue;
      }
      if (!seenFolders.emplace(static_cast<std::uint64_t>(st.st_dev), static_cast<std::uint64_t>(st.st_ino)).second) {
        continue;
      }
    } else if (!seenUris.insert(location->uri()).second) {
      continue;
    }
    survivors.push_back(line);
    found.push_back(*location);
  }
  if (!value.starts_with("roots:") && survivors.size() != lines.size()) {
    (void)updateTextFileAtomic(
        trashRegistryPath(),
        [&survivors](const std::optional<std::string>&) -> std::expected<std::optional<std::string>, std::string> {
          std::string text;
          for (const auto& line : survivors) {
            text += line;
            text += '\n';
          }
          return text;
        }
    );
  }
  return found;
}
