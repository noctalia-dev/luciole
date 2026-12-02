#include "fs/trash_info.h"

#include "fs/cancel_token.h"
#include "fs/filename.h"
#include "fs/gio_interop.h"
#include "fs/system_mounts.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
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

namespace {
  // Filesystems that hold no user files; their trash is nobody's to list.
  bool scannableFilesystem(const std::string& type) {
    static const std::set<std::string> kSkip{
        "autofs",     "binfmt_misc", "bpf",       "cgroup",   "cgroup2", "configfs", "debugfs", "devpts", "devtmpfs",
        "efivarfs",   "fusectl",     "hugetlbfs", "mqueue",   "nsfs",    "overlay",  "proc",    "pstore", "ramfs",
        "rpc_pipefs", "securityfs",  "selinuxfs", "squashfs", "sysfs",   "tmpfs",    "tracefs",
    };
    return !kSkip.contains(type);
  }
  // Hidden folders and symlinks are never entered, huge trees like /home will be limited.
  void walkTrashDirs(
      const std::filesystem::path& dir, std::size_t depth, std::size_t maxDepth, std::size_t& budget,
      std::vector<std::filesystem::path>& found, const luciole::CancelToken* token
  ) {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::directory_iterator{}; it.increment(ec)) {
      if (budget == 0 || (token != nullptr && token->cancelled())) {
        return;
      }
      const std::filesystem::path name = it->path().filename();
      if (it->is_symlink(ec) || ec || !it->is_directory(ec) || ec) {
        continue;
      }
      // The scan feeds Trash and Empty Trash, so it must only ever discover the current
      // user's folders; uid-mapped shares can carry another user's .Trash-<uid>.
      if (scanAcceptsTrashName(name.native())) {
        std::error_code filesEc;
        if (std::filesystem::is_directory(it->path() / "files", filesEc) && !filesEc) {
          found.push_back(it->path());
        }
        continue;
      }
      if (!name.native().starts_with('.') && depth < maxDepth) {
        --budget;
        walkTrashDirs(it->path(), depth + 1, maxDepth, budget, found, token);
      }
    }
  }
} // namespace

std::vector<luciole::Location>
luciole::boundaryTrashFoldersUnder(const std::filesystem::path& root, std::size_t maxDepth) {
  std::size_t budget = 20000;
  std::vector<std::filesystem::path> dirs;
  walkTrashDirs(root, 0, maxDepth, budget, dirs, nullptr);
  std::vector<Location> found;
  found.reserve(dirs.size());
  for (const auto& dir : dirs) {
    found.push_back(Location::fromPath(dir.native()));
  }
  return found;
}
std::vector<luciole::Location> luciole::boundaryTrashFolders(const CancelToken& token, std::size_t maxDepth) {
  // LUCIOLE_TRASH_BOUNDARY: "off" disables the scan
  // "roots:a:b" scans exactly those fixture roots instead of mountinfo.
  const char* setting = std::getenv("LUCIOLE_TRASH_BOUNDARY");
  const std::string_view value = setting != nullptr ? std::string_view(setting) : std::string_view();
  if (value == "off") {
    return {};
  }
  std::vector<Location> found;
  if (value.starts_with("roots:")) {
    std::string_view roots = value.substr(std::strlen("roots:"));
    while (!roots.empty()) {
      const auto sep = roots.find(':');
      const auto part = roots.substr(0, sep);
      if (!part.empty()) {
        for (const auto& dir : boundaryTrashFoldersUnder(std::filesystem::path(part), maxDepth)) {
          found.push_back(dir);
        }
      }
      if (sep == std::string_view::npos) {
        break;
      }
      roots.remove_prefix(sep + 1);
    }
    return found;
  }
  std::set<std::string> visited;
  std::set<std::pair<std::uint64_t, std::uint64_t>> seenFolders;
  for (const auto& mount : readMountedFilesystems()) {
    if (token.cancelled()) {
      break;
    }
    // "/" and /run hold no boundary trash worth walking; the hidden-folder rule keeps GVfs's home trash out.
    if (!scannableFilesystem(mount.type)
        || mount.path == "/"
        || mount.path.starts_with("/run")
        || mount.path.starts_with("/snap")
        || !visited.insert(mount.path).second) {
      continue;
    }
    std::size_t budget = 20000;
    std::vector<std::filesystem::path> dirs;
    walkTrashDirs(mount.path, 0, maxDepth, budget, dirs, &token);
    for (const auto& dir : dirs) {
      // One subvolume mounted at several paths is one trash folder; dedupe by identity, not path.
      struct stat st{};
      if (::stat(dir.c_str(), &st) == 0
          && S_ISDIR(st.st_mode)
          && !seenFolders.emplace(static_cast<std::uint64_t>(st.st_dev), static_cast<std::uint64_t>(st.st_ino))
                  .second) {
        continue;
      }
      found.push_back(Location::fromPath(dir.native()));
    }
  }
  return found;
}
