#include "operations/trash_service.h"

#include "config/keybinds.h"
#include "fs/background_job.h"
#include "fs/gio_interop.h"
#include "fs/posix_fd.h"
#include "fs/system_mounts.h"
#include "fs/transfer_types.h"
#include "fs/trash_info.h"
#include "i18n/i18n.h"
#include "operations/conflict_gate.h"

#include <array>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <map>
#include <memory>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
  struct Parent {
    std::string path;
    luciole::Fd directory;
    explicit Parent(std::string path)
        : path(std::move(path)),
          directory(luciole::checkedFd(::open(this->path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC))) {}
  };
  struct Target {
    luciole::Location location;
    std::string name;
    luciole::Fd item;
    std::shared_ptr<Parent> parent;
    Target(luciole::Location location, std::string name, std::shared_ptr<Parent> parent)
        : location(std::move(location)), name(std::move(name)),
          item(
              luciole::checkedFd(::openat(parent->directory.get(), this->name.c_str(), O_PATH | O_NOFOLLOW | O_CLOEXEC))
          ),
          parent(std::move(parent)) {}
  };
  // GVfs network items (sftp://, smb://, dav://) have no fds; they stage through GFile operations.
  struct RemoteTarget {
    luciole::Location location;
    std::string name;
  };
  struct Prepared {
    std::map<std::string, std::shared_ptr<Parent>> parents;
    std::vector<std::unique_ptr<Target>> targets;
    std::vector<std::unique_ptr<RemoteTarget>> remoteTargets;
  };
  struct Reply {
    std::shared_ptr<Prepared> prepared;
    std::vector<luciole::TrashResult> results;
    bool finished = false;
  };
  std::string uniqueTrashName(std::string_view base, int index) {
    if (index == 1) {
      return std::string(base);
    }
    const auto dot = base.find('.');
    if (dot != std::string_view::npos) {
      return std::string(base.substr(0, dot)) + "." + std::to_string(index) + std::string(base.substr(dot));
    }
    return std::string(base) + "." + std::to_string(index);
  }
  // GLib refuses per-mount Trash on system-internal or subvolume mounts and on filesystems that cannot
  // host or prove a .Trash-uid folder (nested subvolumes, ntfs-3g, CIFS, GVfs FUSE mounts). Staging an
  // item into a trash directory uses the freedesktop .Trash-<uid> shape with Path= relative to the
  // boundary folder (GLib itself only writes this layout for volume-root trashes). The info file is
  // reserved with O_EXCL and complete before the payload lands. Only a rename on the same storage.
  void stageIntoTrash(const Target& target, const std::string& root, const std::string& original, bool* crossDevice) {
    struct stat pinned{};
    if (::fstat(target.item.get(), &pinned) != 0) {
      luciole::throwErrno(errno);
    }
    if (!S_ISREG(pinned.st_mode) && !S_ISDIR(pinned.st_mode) && !S_ISLNK(pinned.st_mode)) {
      luciole::throwFileError(
          luciole::FileErrorKind::Unsupported, i18n::tr("operations.trash-service.only-files-folders-and-links-can")
      );
    }
    // Remove trash folders this attempt created; pre-existing ones stay untouched.
    std::vector<std::string> created;
    const auto releaseTrashDirs = [&] {
      for (const auto& directory : created | std::views::reverse) {
        ::rmdir(directory.c_str());
      }
    };
    for (const auto& directory : {root, root + "/info", root + "/files"}) {
      if (::mkdir(directory.c_str(), 0700) == 0) {
        created.push_back(directory);
      } else if (errno != EEXIST) {
        releaseTrashDirs();
        luciole::throwErrno(errno);
      }
    }
    // A world-writable mount root could hold a planted .Trash-<uid> (symlink or foreign owner)
    // that redirects the reservation; the folder must be our own real directory.
    struct stat trashStat{};
    if (::lstat(root.c_str(), &trashStat) != 0 || !S_ISDIR(trashStat.st_mode) || trashStat.st_uid != ::geteuid()) {
      releaseTrashDirs();
      luciole::throwErrno(EACCES);
    }
    const auto infoFd = ::open((root + "/info").c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (infoFd < 0) {
      const auto code = errno;
      releaseTrashDirs();
      luciole::throwErrno(code);
    }
    const luciole::Fd infoDirectory(infoFd);
    const auto filesFd = ::open((root + "/files").c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (filesFd < 0) {
      const auto code = errno;
      releaseTrashDirs();
      luciole::throwErrno(code);
    }
    const luciole::Fd filesDirectory(filesFd);
    std::string base = target.name;
    // Reserve the .trashinfo exclusively, then rename without replacing: a payload-only clash
    // (orphan in files/ with no info) retries under the next unique name instead of clobbering.
    for (int index = 1;; ++index) {
      const auto candidate = uniqueTrashName(base, index);
      const auto infoName = candidate + ".trashinfo";
      const auto rawFd = ::openat(infoDirectory.get(), infoName.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
      if (rawFd < 0) {
        if (errno == ENAMETOOLONG && base.size() > std::string_view(".trashinfo").size()) {
          base.resize(base.size() - std::string_view(".trashinfo").size());
          --index;
          continue;
        }
        if (errno != EEXIST) {
          luciole::throwErrno(errno);
        }
        continue;
      }
      luciole::Fd reservation(rawFd);
      char deletionDate[20]{};
      std::time_t now = std::time(nullptr);
      struct tm local{};
      const bool dated = ::localtime_r(&now, &local) != nullptr
          && std::strftime(deletionDate, sizeof(deletionDate), "%Y-%m-%dT%H:%M:%S", &local) != 0;
      const luciole::GString escaped(g_uri_escape_string(original.c_str(), "/", FALSE));
      const std::string contents = dated ? "[Trash Info]\nPath="
              + std::string(escaped ? escaped.get() : original.c_str())
              + "\nDeletionDate="
              + deletionDate
              + "\n"
                                         : std::string();
      bool written = dated;
      for (std::size_t offset = 0; written && offset < contents.size();) {
        const auto chunk = ::write(reservation.get(), contents.data() + offset, contents.size() - offset);
        if (chunk < 0 && errno == EINTR) {
          continue;
        }
        if (chunk <= 0) {
          written = false;
          break;
        }
        offset += static_cast<std::size_t>(chunk);
      }
      if (reservation.close() != 0) {
        written = false;
      }
      if (!written) {
        const auto code = errno;
        ::unlinkat(infoDirectory.get(), infoName.c_str(), 0);
        releaseTrashDirs();
        if (!dated) {
          luciole::throwFileError(
              luciole::FileErrorKind::Other, i18n::tr("operations.trash-service.could-not-record-trash-deletion-date")
          );
        }
        luciole::throwErrno(code);
      }
      int code = 0;
      if (::renameat2(
              target.parent->directory.get(), target.name.c_str(), filesDirectory.get(), candidate.c_str(),
              RENAME_NOREPLACE
          )
          == 0) {
        return;
      }
      code = errno;
      if (code == ENOSYS || code == EINVAL) {
        // Filesystem without NOREPLACE support: plain rename, clashes then surface as EEXIST below.
        if (::renameat(target.parent->directory.get(), target.name.c_str(), filesDirectory.get(), candidate.c_str())
            == 0) {
          return;
        }
        code = errno;
      }
      ::unlinkat(infoDirectory.get(), infoName.c_str(), 0);
      if (code == EEXIST) {
        continue;
      }
      *crossDevice = code == EXDEV;
      releaseTrashDirs();
      luciole::throwErrno(code);
    }
  }
  // Mountinfo encodes spaces and control characters in octal.
  std::string unescapeMountField(std::string_view field) {
    std::string result;
    for (std::size_t index = 0; index < field.size(); ++index) {
      if (field[index] == '\\' && index + 3 < field.size() && field[index + 1] == '0') {
        result.push_back(static_cast<char>((field[index + 2] - '0') * 8 + (field[index + 3] - '0')));
        index += 3;
        continue;
      }
      result.push_back(field[index]);
    }
    return result;
  }
  // The deepest folder that can host this item's own Trash: its mount point from mountinfo, else its
  // device boundary, stopping at a btrfs subvolume root (inode 256), because renames never cross one.
  std::optional<std::string> findTrashTopDir(const std::string& path) {
    std::optional<std::string> deepest;
    const auto consider = [&](const std::string& candidate) {
      if (candidate.empty() || (candidate.size() > 1 && !path.starts_with(candidate + "/"))) {
        return;
      }
      if (!deepest || candidate.size() > deepest->size()) {
        deepest = candidate;
      }
    };
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> table(std::fopen("/proc/self/mountinfo", "re"), &std::fclose);
    if (table) {
      std::array<char, 8192> line{};
      while (std::fgets(line.data(), static_cast<int>(line.size()), table.get()) != nullptr) {
        const std::string_view text(line.data());
        std::size_t position = 0;
        for (int field = 0; field < 5; ++field) {
          const auto end = text.find(' ', position);
          if (end == std::string_view::npos) {
            break;
          }
          if (field == 4) {
            consider(unescapeMountField(text.substr(position, end - position)));
          }
          position = end + 1;
        }
      }
    }
    std::filesystem::path directory = std::filesystem::path(path).parent_path();
    struct stat current{};
    if (::stat(directory.c_str(), &current) == 0) {
      while (current.st_ino != 256) {
        const auto up = directory.parent_path();
        if (up == directory) {
          break;
        }
        struct stat parent{};
        if (::stat(up.c_str(), &parent) != 0 || parent.st_dev != current.st_dev) {
          break;
        }
        current = parent;
        directory = up;
      }
      consider(directory.native());
    }
    return deepest;
  }
  // GVfs trashed it itself on a mounted folder; remember that storage's own Trash root so it is listed.
  void registerNativeTrashRootOnSuccess(const Target& target) {
    const auto source = target.location.nativePath();
    if (!source) {
      return;
    }
    const auto top = findTrashTopDir(*source);
    if (!top) {
      return;
    }
    const std::string root = *top + "/.Trash-" + std::to_string(static_cast<unsigned long>(::geteuid()));
    struct stat st{};
    if (::stat(root.c_str(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == ::geteuid()) {
      luciole::registerTrashRoot(root);
    }
  }
  // Staging failed: a file this size or smaller moves into the user's home Trash by copy without
  // asking; larger files decide first. Folders are never pre-sized, their copy stays cancellable.
  constexpr std::uint64_t kCopyToTrashThresholdBytes = 1ULL << 30;

  std::filesystem::path homeTrashRoot() { return std::filesystem::path(g_get_user_data_dir()) / "Trash"; }

  // "too large to recycle" guard.
  bool homeTrashHasSpace(std::uint64_t bytes) {
    struct statvfs vfs{};
    if (::statvfs(homeTrashRoot().parent_path().c_str(), &vfs) != 0) {
      return false;
    }
    const std::uint64_t block = vfs.f_frsize != 0 ? vfs.f_frsize : 1;
    const std::uint64_t needed = bytes / block + (bytes % block != 0 ? 1 : 0);
    return vfs.f_bavail >= needed;
  }

  [[noreturn]] void throwTrashCopyOther() {
    luciole::throwFileError(
        luciole::FileErrorKind::Other, i18n::tr("operations.trash-service.could-not-move-item-to-trash")
    );
  }

  bool deleteGFileTree(GFile* file, GCancellable* cancellable) {
    GError* raw = nullptr;
    if (g_file_delete(file, cancellable, &raw)) {
      return true;
    }
    g_clear_error(&raw);
    luciole::deleteTreeGFile(file, cancellable, 0);
    GError* checkRaw = nullptr;
    const luciole::GioPtr<GFileInfo> check(
        g_file_query_info(file, G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr, &checkRaw)
    );
    g_clear_error(&checkRaw);
    return check == nullptr;
  }

  void copyTreeGFile(GFile* source, GFile* destination, const luciole::CancelToken& token, unsigned depth) {
    if (token.cancelled()) {
      luciole::throwFileError(
          luciole::FileErrorKind::Cancelled, i18n::tr("operations.trash-service.item-kept-in-place")
      );
    }
    auto* const cancellable = luciole::gioCancellable(token);
    GError* raw = nullptr;
    const luciole::GioPtr<GFileInfo> info(g_file_query_info(
        source, G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, &raw
    ));
    if (!info) {
      const luciole::GErrorPtr error(raw);
      if (error) {
        throw luciole::FileErrorException(luciole::fileError(*error));
      }
      throwTrashCopyOther();
    }
    switch (g_file_info_get_file_type(info.get())) {
    case G_FILE_TYPE_DIRECTORY: {
      GError* mkRaw = nullptr;
      if (!g_file_make_directory(destination, cancellable, &mkRaw)) {
        const luciole::GErrorPtr mkError(mkRaw);
        const bool exists = mkError && mkError->domain == G_IO_ERROR && mkError->code == G_IO_ERROR_EXISTS;
        if (!exists) {
          if (mkError) {
            throw luciole::FileErrorException(luciole::fileError(*mkError));
          }
          throwTrashCopyOther();
        }
      }
      if (depth >= 64) {
        luciole::throwFileError(
            luciole::FileErrorKind::Unsupported, i18n::tr("operations.trash-service.only-files-folders-and-links-can")
        );
      }
      GError* enumRaw = nullptr;
      const luciole::GioPtr<GFileEnumerator> walker(g_file_enumerate_children(
          source, G_FILE_ATTRIBUTE_STANDARD_NAME, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, &enumRaw
      ));
      if (!walker) {
        const luciole::GErrorPtr enumError(enumRaw);
        if (enumError) {
          throw luciole::FileErrorException(luciole::fileError(*enumError));
        }
        throwTrashCopyOther();
      }
      for (;;) {
        enumRaw = nullptr;
        const luciole::GioPtr<GFileInfo> child(g_file_enumerator_next_file(walker.get(), cancellable, &enumRaw));
        if (enumRaw != nullptr) {
          const luciole::GErrorPtr enumError(enumRaw);
          throw luciole::FileErrorException(luciole::fileError(*enumError));
        }
        if (!child) {
          break;
        }
        const char* name = g_file_info_get_name(child.get());
        if (name == nullptr) {
          continue;
        }
        const luciole::GioPtr<GFile> childSource(g_file_get_child(source, name));
        const luciole::GioPtr<GFile> childDestination(g_file_get_child(destination, name));
        copyTreeGFile(childSource.get(), childDestination.get(), token, depth + 1);
      }
      break;
    }
    case G_FILE_TYPE_SYMBOLIC_LINK: {
      // The raw link target is only obtainable locally (no public GIO attribute or vfunc serves it);
      // a network link in a copy fallback stays where it is rather than being rewritten to a resolved path.
      const char* native = g_file_peek_path(source);
      if (native == nullptr) {
        luciole::throwFileError(
            luciole::FileErrorKind::Unsupported, i18n::tr("operations.trash-service.only-files-folders-and-links-can")
        );
      }
      std::array<char, PATH_MAX> buffer{};
      const auto length = ::readlink(native, buffer.data(), buffer.size() - 1);
      if (length < 0) {
        luciole::throwErrno(errno);
      }
      const std::string target(buffer.data(), static_cast<std::size_t>(length));
      GError* mkRaw = nullptr;
      if (!g_file_make_symbolic_link(destination, target.c_str(), cancellable, &mkRaw)) {
        const luciole::GErrorPtr mkError(mkRaw);
        if (mkError) {
          throw luciole::FileErrorException(luciole::fileError(*mkError));
        }
        throwTrashCopyOther();
      }
      break;
    }
    default: {
      GError* copyRaw = nullptr;
      if (!g_file_copy(source, destination, G_FILE_COPY_NONE, cancellable, nullptr, nullptr, &copyRaw)) {
        const luciole::GErrorPtr copyError(copyRaw);
        if (copyError) {
          throw luciole::FileErrorException(luciole::fileError(*copyError));
        }
        throwTrashCopyOther();
      }
      break;
    }
    }
  }
  // Copy fallback into the home Trash, same reservation discipline as staging: exclusive
  // .trashinfo first, payload only under the matching unique name; a failed copy leaves nothing behind.
  void copyToHomeTrash(const luciole::CancelToken& token, const luciole::Location& location, const std::string& name) {
    if (token.cancelled()) {
      luciole::throwFileError(
          luciole::FileErrorKind::Cancelled, i18n::tr("operations.trash-service.item-kept-in-place")
      );
    }
    auto* const cancellable = luciole::gioCancellable(token);
    std::error_code ec;
    std::filesystem::create_directories(homeTrashRoot() / "files", ec);
    std::filesystem::create_directories(homeTrashRoot() / "info", ec);
    const luciole::GioPtr<GFile> infoDirectory =
        luciole::gioFile(luciole::Location::fromPath((homeTrashRoot() / "info").native()));
    const luciole::GioPtr<GFile> filesDirectory =
        luciole::gioFile(luciole::Location::fromPath((homeTrashRoot() / "files").native()));
    const luciole::GioPtr<GFile> source = luciole::gioFile(location);
    // Native originals record an absolute path; network ones record their URI, which our own restore round-trips.
    const std::string original = location.nativePath().value_or(location.uri());
    std::string base = name;
    for (int index = 1;; ++index) {
      if (token.cancelled()) {
        luciole::throwFileError(
            luciole::FileErrorKind::Cancelled, i18n::tr("operations.trash-service.item-kept-in-place")
        );
      }
      const auto candidate = uniqueTrashName(base, index);
      const luciole::GioPtr<GFile> reservation(
          g_file_get_child(infoDirectory.get(), (candidate + ".trashinfo").c_str())
      );
      GError* raw = nullptr;
      GFileOutputStream* rawStream = g_file_create(reservation.get(), G_FILE_CREATE_PRIVATE, cancellable, &raw);
      if (rawStream == nullptr) {
        const luciole::GErrorPtr error(raw);
        if (error && error->domain == G_IO_ERROR && error->code == G_IO_ERROR_EXISTS) {
          continue;
        }
        if (error
            && error->domain == G_IO_ERROR
            && error->code == G_IO_ERROR_FILENAME_TOO_LONG
            && base.size() > std::string_view(".trashinfo").size()) {
          base.resize(base.size() - std::string_view(".trashinfo").size());
          --index;
          continue;
        }
        if (error) {
          throw luciole::FileErrorException(luciole::fileError(*error));
        }
        luciole::throwFileError(
            luciole::FileErrorKind::Other, i18n::tr("operations.trash-service.could-not-create-trash-info")
        );
      }
      luciole::GioPtr<GFileOutputStream> stream(rawStream);
      char deletionDate[20]{};
      const std::time_t now = std::time(nullptr);
      struct tm local{};
      const bool dated = ::localtime_r(&now, &local) != nullptr
          && std::strftime(deletionDate, sizeof(deletionDate), "%Y-%m-%dT%H:%M:%S", &local) != 0;
      const luciole::GString escaped(g_uri_escape_string(original.c_str(), "/", FALSE));
      const std::string contents = dated ? "[Trash Info]\nPath="
              + std::string(escaped ? escaped.get() : original.c_str())
              + "\nDeletionDate="
              + deletionDate
              + "\n"
                                         : std::string();
      gsize written = 0;
      const bool writtenOk =
          dated
          && g_output_stream_write_all(
              G_OUTPUT_STREAM(stream.get()), contents.data(), contents.size(), &written, cancellable, nullptr
          )
          && written == contents.size()
          && g_output_stream_close(G_OUTPUT_STREAM(stream.get()), cancellable, nullptr);
      stream.reset();
      if (!writtenOk) {
        g_file_delete(reservation.get(), nullptr, nullptr);
        if (!dated) {
          luciole::throwFileError(
              luciole::FileErrorKind::Other, i18n::tr("operations.trash-service.could-not-record-trash-deletion-date")
          );
        }
        luciole::throwFileError(
            luciole::FileErrorKind::Other, i18n::tr("operations.trash-service.could-not-write-trash-info")
        );
      }
      const luciole::GioPtr<GFile> destination(g_file_get_child(filesDirectory.get(), candidate.c_str()));
      try {
        copyTreeGFile(source.get(), destination.get(), token, 0);
      } catch (const std::exception&) {
        g_file_delete(reservation.get(), nullptr, nullptr);
        luciole::deleteTreeGFile(destination.get(), cancellable, 0);
        throw;
      }
      if (!deleteGFileTree(source.get(), cancellable)) {
        // The copy exists but the source survived: remove the copy and keep the item, never double-list it.
        luciole::deleteTreeGFile(destination.get(), cancellable, 0);
        g_file_delete(reservation.get(), nullptr, nullptr);
        throwTrashCopyOther();
      }
      return;
    }
  }
  // The storage itself refuses the GVfs Trash: write the .Trash-uid folder on it.
  // When that folder cannot be written, report an error instead.
  // Name the live keybind for permanent deletion; unbound commands get a hint.
  std::string permanentDeletionHint() {
    for (const auto& chord : luciole::activeKeybinds().chords(luciole::KeybindCommand::DeletePermanently)) {
      if (chord) {
        return i18n::tr(
            "operations.trash-service.this-storage-does-not-accept-trash", "keybind", luciole::keybindChordLabel(*chord)
        );
      }
    }
    return i18n::tr("operations.trash-service.this-storage-does-not-accept-trash-no-keybind");
  }

  // Trash root candidates, shallowest first: the mount root, then the item's own ancestors down to
  // its folder. SMB referrals and similar in-mount boundaries make renames to the mount root EXDEV,
  // so staging retries at the nearest folder boundary that can still host the item by rename.
  void trashViaFallback(const Target& target) {
    const std::string source = *target.location.nativePath();
    if (const auto top = findTrashTopDir(source); top) {
      std::vector<std::string> roots{*top};
      std::vector<std::string> deeper;
      for (auto folder = std::filesystem::path(source).parent_path(); folder.native() != *top;
           folder = folder.parent_path()) {
        deeper.push_back(folder.native());
        if (folder.parent_path() == folder) {
          break;
        }
      }
      roots.insert(roots.end(), deeper.rbegin(), deeper.rend());
      for (const auto& ancestor : roots) {
        const auto root = ancestor + "/.Trash-" + std::to_string(static_cast<unsigned long>(::geteuid()));
        std::string original = source;
        if (original.size() > ancestor.size() + 1
            && original.starts_with(ancestor)
            && original[ancestor.size()] == '/') {
          original.erase(0, ancestor.size() + 1);
        }
        bool crossDevice = false;
        try {
          stageIntoTrash(target, root, original, &crossDevice);
          luciole::registerTrashRoot(root);
          return;
        } catch (const std::exception&) {
          if (luciole::currentFileError().kind == luciole::FileErrorKind::Cancelled) {
            throw;
          }
          if (!crossDevice) {
            break;
          }
        }
      }
    }
    luciole::throwFileError(luciole::FileErrorKind::Unsupported, permanentDeletionHint());
  }

  void removeCreatedRemoteDirs(const std::vector<luciole::GioPtr<GFile>>& created, GCancellable* cancellable) {
    for (const auto& file : created | std::views::reverse) {
      g_file_delete(file.get(), cancellable, nullptr);
    }
  }
  // The GFile twin of stageIntoTrash for GVfs network items: make the .Trash-uid folders, write the
  // .trashinfo exclusively, then rename on the server. NO_FALLBACK_FOR_MOVE keeps any transfer out.
  void stageRemoteIntoTrash(
      const RemoteTarget& target, const luciole::Location& ancestor, const std::string& original,
      const luciole::CancelToken& token
  ) {
    const auto trashLocation = ancestor.child(".Trash-" + std::to_string(static_cast<unsigned long>(::geteuid())));
    const luciole::GioPtr<GFile> trashRoot = luciole::gioFile(trashLocation);
    const luciole::GioPtr<GFile> infoDirectory(g_file_get_child(trashRoot.get(), "info"));
    const luciole::GioPtr<GFile> filesDirectory(g_file_get_child(trashRoot.get(), "files"));
    std::vector<luciole::GioPtr<GFile>> created;
    auto ensureDirectory = [&](GFile* directory) {
      GError* raw = nullptr;
      if (g_file_make_directory(directory, luciole::gioCancellable(token), &raw)) {
        created.emplace_back(g_object_ref(directory));
        return;
      }
      const luciole::GErrorPtr error(raw);
      if (!error || (error->domain == G_IO_ERROR && error->code == G_IO_ERROR_EXISTS)) {
        return;
      }
      removeCreatedRemoteDirs(created, luciole::gioCancellable(token));
      throw luciole::FileErrorException(luciole::fileError(*error));
    };
    ensureDirectory(trashRoot.get());
    ensureDirectory(infoDirectory.get());
    ensureDirectory(filesDirectory.get());
    std::string base = target.name;
    std::string candidate;
    std::string infoName;
    GFileOutputStream* rawStream = nullptr;
    GFile* infoFile = nullptr;
    for (int index = 1;;) {
      candidate = uniqueTrashName(base, index);
      infoName = candidate + ".trashinfo";
      infoFile = g_file_get_child(infoDirectory.get(), infoName.c_str());
      GError* raw = nullptr;
      rawStream = g_file_create(infoFile, G_FILE_CREATE_PRIVATE, luciole::gioCancellable(token), &raw);
      if (rawStream != nullptr) {
        break;
      }
      const luciole::GErrorPtr error(raw);
      g_object_unref(infoFile);
      infoFile = nullptr;
      if (error && error->domain == G_IO_ERROR && error->code == G_IO_ERROR_EXISTS) {
        ++index;
        continue;
      }
      if (error
          && error->domain == G_IO_ERROR
          && error->code == G_IO_ERROR_FILENAME_TOO_LONG
          && base.size() > std::string_view(".trashinfo").size()) {
        base.resize(base.size() - std::string_view(".trashinfo").size());
        index = 1;
        continue;
      }
      removeCreatedRemoteDirs(created, luciole::gioCancellable(token));
      if (error) {
        throw luciole::FileErrorException(luciole::fileError(*error));
      }
      luciole::throwFileError(
          luciole::FileErrorKind::Other, i18n::tr("operations.trash-service.could-not-create-trash-info")
      );
    }
    luciole::GioPtr<GFileOutputStream> stream(rawStream);
    const luciole::GioPtr<GFile> reservation(infoFile);
    const auto discardReservation = [&] {
      g_output_stream_close(G_OUTPUT_STREAM(stream.get()), nullptr, nullptr);
      stream.reset();
      g_file_delete(reservation.get(), nullptr, nullptr);
    };
    char deletionDate[20]{};
    std::time_t now = std::time(nullptr);
    struct tm local{};
    if (::localtime_r(&now, &local) == nullptr
        || std::strftime(deletionDate, sizeof(deletionDate), "%Y-%m-%dT%H:%M:%S", &local) == 0) {
      discardReservation();
      removeCreatedRemoteDirs(created, luciole::gioCancellable(token));
      luciole::throwFileError(
          luciole::FileErrorKind::Other, i18n::tr("operations.trash-service.could-not-record-trash-deletion-date")
      );
    }
    const luciole::GString escaped(g_uri_escape_string(original.c_str(), "/", FALSE));
    const std::string contents = "[Trash Info]\nPath="
        + std::string(escaped ? escaped.get() : original.c_str())
        + "\nDeletionDate="
        + deletionDate
        + "\n";
    gsize written = 0;
    if (!g_output_stream_write_all(
            G_OUTPUT_STREAM(stream.get()), contents.data(), static_cast<gsize>(contents.size()), &written,
            luciole::gioCancellable(token), nullptr
        )
        || written != contents.size()
        || !g_output_stream_close(G_OUTPUT_STREAM(stream.get()), luciole::gioCancellable(token), nullptr)) {
      discardReservation();
      removeCreatedRemoteDirs(created, luciole::gioCancellable(token));
      luciole::throwFileError(
          luciole::FileErrorKind::Other, i18n::tr("operations.trash-service.could-not-write-trash-info")
      );
    }
    stream.reset(); // fully written; the payload move now decides whether the info file stays
    const luciole::GioPtr<GFile> destination(g_file_get_child(filesDirectory.get(), candidate.c_str()));
    GError* raw = nullptr;
    const gboolean moved = g_file_move(
        luciole::gioFile(target.location).get(), destination.get(),
        static_cast<GFileCopyFlags>(G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_NO_FALLBACK_FOR_MOVE),
        luciole::gioCancellable(token), nullptr, nullptr, &raw
    );
    if (!moved) {
      const luciole::GErrorPtr error(raw);
      g_file_delete(reservation.get(), nullptr, nullptr);
      removeCreatedRemoteDirs(created, luciole::gioCancellable(token));
      if (error) {
        throw luciole::FileErrorException(luciole::fileError(*error));
      }
      luciole::throwFileError(
          luciole::FileErrorKind::Other, i18n::tr("operations.trash-service.could-not-move-item-to-trash")
      );
    }
  }
  // A server that rejects hidden folders or boundary renames goes to next candidate.
  void trashRemoteViaFallback(const RemoteTarget& target, const luciole::CancelToken& token) {
    std::vector<luciole::Location> ancestors;
    for (auto folder = target.location.parent(); folder; folder = folder->parent()) {
      ancestors.push_back(*folder);
      if (ancestors.size() > 50) {
        break;
      }
    }
    std::vector<luciole::Location> roots;
    const std::unique_ptr<GUri, void (*)(GUri*)> uri(
        g_uri_parse(target.location.uri().c_str(), G_URI_FLAGS_NONE, nullptr), &g_uri_unref
    );
    if (uri && g_uri_get_host(uri.get()) != nullptr) {
      std::string rootUri = std::string(g_uri_get_scheme(uri.get()) ? g_uri_get_scheme(uri.get()) : "") + "://";
      if (g_uri_get_userinfo(uri.get()) != nullptr) {
        rootUri += std::string(g_uri_get_userinfo(uri.get())) + "@";
      }
      rootUri += g_uri_get_host(uri.get());
      if (g_uri_get_port(uri.get()) > 0) {
        rootUri += ":" + std::to_string(g_uri_get_port(uri.get()));
      }
      rootUri += '/';
      roots.push_back(luciole::Location::fromUri(rootUri));
    }
    roots.insert(roots.end(), ancestors.rbegin(), ancestors.rend());
    const std::string sourceUri = target.location.uri();
    for (const auto& ancestor : roots) {
      const std::string ancestorUri = ancestor.uri();
      std::string original = sourceUri;
      if (sourceUri.size() > ancestorUri.size() + 1
          && sourceUri.starts_with(ancestorUri)
          && sourceUri[ancestorUri.size()] == '/') {
        original = sourceUri.substr(ancestorUri.size() + 1);
        if (const luciole::GString unescaped(g_uri_unescape_string(original.c_str(), nullptr)); unescaped) {
          original = unescaped.get();
        }
      }
      try {
        stageRemoteIntoTrash(target, ancestor, original, token);
        luciole::registerTrashRoot(
            ancestor.child(".Trash-" + std::to_string(static_cast<unsigned long>(::geteuid()))).uri()
        );
        return;
      } catch (const std::exception&) {
        if (luciole::currentFileError().kind == luciole::FileErrorKind::Cancelled) {
          throw;
        }
      }
    }
    luciole::throwFileError(luciole::FileErrorKind::Unsupported, permanentDeletionHint());
  }
} // namespace

void luciole::stageRemoteItemIntoTrash(
    const Location& source, const std::string& name, const Location& ancestor, const std::string& original,
    const CancelToken& token
) {
  stageRemoteIntoTrash(RemoteTarget{.location = source, .name = name}, ancestor, original, token);
}

void luciole::trashRemoteItemViaFallback(const Location& source, const CancelToken& token) {
  trashRemoteViaFallback(RemoteTarget{.location = source, .name = source.basename().value_or(std::string{})}, token);
}

struct luciole::TrashService::State {
  TrashSnapshot snapshot;
  std::shared_ptr<Prepared> prepared;
  CancelToken token;
  ConflictGate<TransferConflict, TransferConflictChoice> gate;
  std::atomic<std::size_t> completed{0};
  bool active = false;
  std::function<void()> changed;
  void notify() const {
    const auto callback = changed;
    if (callback) {
      callback();
    }
  }
  luciole::TrashOutcome handleStagingFailure(
      const CancelToken& token, const luciole::Location& location, const std::string& name,
      std::optional<std::pair<bool, std::uint64_t>> facts, luciole::FileError& failure
  ) {
    bool directory = false;
    std::uint64_t size = 0;
    if (facts) {
      directory = facts->first;
      size = facts->second;
    } else {
      GError* raw = nullptr;
      const luciole::GioPtr<GFileInfo> info(g_file_query_info(
          gioFile(location).get(), G_FILE_ATTRIBUTE_STANDARD_TYPE "," G_FILE_ATTRIBUTE_STANDARD_SIZE,
          G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, gioCancellable(token), &raw
      ));
      if (info) {
        directory = g_file_info_get_file_type(info.get()) == G_FILE_TYPE_DIRECTORY;
        size = static_cast<std::uint64_t>(g_file_info_get_size(info.get()));
      } else {
        g_clear_error(&raw);
        directory = true; // unknown shape: never block on sizing, the copy is cancellable anyway
      }
    }
    bool copyFailed = false;
    if (directory || (size <= kCopyToTrashThresholdBytes && homeTrashHasSpace(size))) {
      try {
        copyToHomeTrash(token, location, name);
        return TrashOutcome::Trashed;
      } catch (const std::exception&) {
        if (token.cancelled()) {
          failure = {
              .kind = FileErrorKind::Cancelled, .message = i18n::tr("operations.trash-service.item-kept-in-place")
          };
          return TrashOutcome::Cancelled;
        }
        failure = currentFileError();
        copyFailed = true;
      }
    }
    const bool canCopy = !copyFailed && (directory || homeTrashHasSpace(size));
    const auto choice = gate.ask(
        TransferConflict{
            .id = 0,
            .source = location,
            .destination = location,
            .name = name,
            .sourceDirectory = directory,
            .destinationDirectory = false,
            .sourceSize = directory ? std::nullopt : std::optional(size),
            .destinationSize = std::nullopt,
            .sourceModified = std::nullopt,
            .destinationModified = std::nullopt,
            .canMerge = false,
            .canApplyToAll = false,
            .scopeLabel = {},
            .permanentDeleteOffer = true,
            .trashStageFailure = true,
            .canCopyToTrash = canCopy,
        },
        token, [this] { notify(); }
    );
    if (choice == TransferConflictChoice::KeepBoth) {
      try {
        copyToHomeTrash(token, location, name);
        return TrashOutcome::Trashed;
      } catch (const std::exception&) {
        failure = currentFileError();
        if (token.cancelled()) {
          failure = {
              .kind = FileErrorKind::Cancelled, .message = i18n::tr("operations.trash-service.item-kept-in-place")
          };
          return TrashOutcome::Cancelled;
        }
      }
    }
    if (choice == TransferConflictChoice::Replace) {
      GError* raw = nullptr;
      if (g_file_delete(gioFile(location).get(), gioCancellable(token), &raw) == FALSE) {
        g_clear_error(&raw);
        deleteTreeGFile(gioFile(location).get(), gioCancellable(token), 0);
      }
      return TrashOutcome::Deleted;
    }
    failure = {.kind = FileErrorKind::Cancelled, .message = i18n::tr("operations.trash-service.item-kept-in-place")};
    return TrashOutcome::Cancelled;
  }
  static void launch(const std::shared_ptr<State>& owner, std::move_only_function<Reply(const CancelToken&)> work) {
    owner->active = true;
    owner->token = CancelToken{};
    runJob<Reply>(
        owner->token, [token = owner->token, work = std::move(work)] mutable { return work(token); },
        [owner, token = owner->token](JobResult<Reply> result) {
          owner->active = false;
          owner->snapshot.error.reset();
          if (!result && result.error().kind != FileErrorKind::Cancelled) {
            owner->snapshot.error = std::move(result.error());
          }
          if (result && result->finished) {
            owner->snapshot.results = std::move(result->results);
            owner->snapshot.status = TrashStatus::Finished;
            owner->prepared.reset();
          } else if (token.cancelled()) {
            owner->snapshot.status = TrashStatus::Cancelled;
            owner->prepared.reset();
          } else if (!result) {
            owner->snapshot.status = TrashStatus::Error;
            owner->prepared.reset();
          } else {
            owner->prepared = std::move(result->prepared);
            owner->snapshot.status = TrashStatus::Ready;
          }
          owner->notify();
        }
    );
    owner->notify();
  }
};

luciole::TrashService::TrashService() : m_state(std::make_shared<State>()) {}
luciole::TrashService::~TrashService() {
  m_state->changed = {};
  cancel();
}
void luciole::TrashService::setChangedCallback(std::function<void()> callback) {
  m_state->changed = std::move(callback);
}
bool luciole::TrashService::busy() const { return m_state->active; }
bool luciole::TrashService::canTrash() const { return !busy() && m_state->prepared != nullptr; }
std::size_t luciole::TrashService::completed() const { return m_state->completed.load(); }
const luciole::TrashSnapshot& luciole::TrashService::snapshot() const { return m_state->snapshot; }
void luciole::TrashService::cancel() {
  m_state->token.cancel();
  m_state->gate.wake();
  m_state->prepared.reset();
  if (!busy() && m_state->snapshot.status != TrashStatus::Finished) {
    m_state->snapshot.status = TrashStatus::Cancelled;
  }
}
std::optional<luciole::TransferConflict> luciole::TrashService::conflict() const { return m_state->gate.pending(); }
bool luciole::TrashService::resolve(std::uint64_t id, TransferConflictChoice choice) {
  return m_state->gate.resolve(id, choice, [&](const TransferConflict& conflict) {
    if (choice == TransferConflictChoice::Merge) {
      return false;
    }
    // Keep Both is the copy-to-Trash answer of a storage-refusal offer, nothing else.
    if (choice == TransferConflictChoice::KeepBoth) {
      return conflict.trashStageFailure;
    }
    if (choice == TransferConflictChoice::Cancel) {
      m_state->token.cancel();
      return true;
    }
    return true;
  });
}
bool luciole::TrashService::prepare(const Location& parent, std::vector<Location> sources) {
  return prepareSources(parent, std::move(sources));
}
bool luciole::TrashService::prepare(std::vector<Location> sources) {
  return prepareSources(std::nullopt, std::move(sources));
}
bool luciole::TrashService::prepareSources(const std::optional<Location>& parent, std::vector<Location> sources) {
  if (busy() || sources.empty() || sources.size() > 4096) {
    return false;
  }
  m_state->prepared.reset();
  m_state->completed.store(0);
  m_state->snapshot = {.status = TrashStatus::Preparing, .results = {}, .error = {}};
  for (const auto& source : sources) {
    m_state->snapshot.results.push_back({source, TrashOutcome::Cancelled, {}});
  }
  State::launch(m_state, [parent, sources = std::move(sources)](const CancelToken& token) {
    const auto expectedParent = parent ? parent->nativePath() : std::nullopt;
    const bool remoteParent = parent && !expectedParent;
    if (remoteParent && !transferLocationSupported(*parent)) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("operations.trash-service.moving-remote-items-to-trash-is"));
    }
    const auto sourceMounts = openSystemMounts(sources, token, false);
    const auto parentMount = parent ? openSystemMount(*parent, token, true) : Fd{};
    auto prepared = std::make_shared<Prepared>();
    std::set<std::string, std::less<>> paths;
    std::set<std::string, std::less<>> uris;
    bool sawNative = false;
    bool sawRemote = false;
    for (const auto& source : sources) {
      if (token.cancelled()) {
        return Reply{};
      }
      if (!source.isNative()) {
        // Network items stage server-side through GFile operations, validated by URI only.
        sawRemote = true;
        if (!transferLocationSupported(source)) {
          throwFileError(
              FileErrorKind::InvalidArgument, i18n::tr("operations.trash-service.moving-remote-items-to-trash-is")
          );
        }
        const auto sourceParent = source.parent();
        if (!sourceParent || !source.basename() || source.basename()->empty() || source.basename() == ".") {
          throwFileError(
              FileErrorKind::InvalidArgument,
              i18n::tr("operations.trash-service.trash-selection-contains-invalid-or-repeated")
          );
        }
        if (parent && *sourceParent != *parent) {
          throwFileError(
              FileErrorKind::InvalidArgument,
              i18n::tr("operations.trash-service.containing-folder-changed-select-items-again")
          );
        }
        if (!uris.insert(source.uri()).second) {
          throwFileError(
              FileErrorKind::InvalidArgument,
              i18n::tr("operations.trash-service.trash-selection-contains-invalid-or-repeated")
          );
        }
        continue;
      }
      sawNative = true;
      if (remoteParent) {
        throwFileError(
            FileErrorKind::InvalidArgument,
            i18n::tr("operations.trash-service.containing-folder-changed-select-items-again")
        );
      }
      const auto native = source.nativePath();
      if (!native || (expectedParent && std::filesystem::path(*native).parent_path().native() != *expectedParent)) {
        throwFileError(
            FileErrorKind::InvalidArgument,
            i18n::tr("operations.trash-service.trash-requires-native-items-from-expected")
        );
      }
      const auto name = std::filesystem::path(*native).filename().native();
      if (native->size() >= PATH_MAX || name.empty() || name == "." || name == ".." || !paths.insert(*native).second) {
        throwFileError(
            FileErrorKind::InvalidArgument,
            i18n::tr("operations.trash-service.trash-selection-contains-invalid-or-repeated")
        );
      }
    }
    for (const auto& path : paths) {
      for (auto separator = path.find('/', 1); separator != std::string::npos;
           separator = path.find('/', separator + 1)) {
        if (paths.contains(std::string_view(path).substr(0, separator))) {
          throwFileError(
              FileErrorKind::InvalidArgument,
              i18n::tr("operations.trash-service.trash-selection-contains-overlapping-items")
          );
        }
      }
    }
    if (sawNative && sawRemote) {
      throwFileError(
          FileErrorKind::InvalidArgument, i18n::tr("operations.trash-service.local-and-network-items-cannot")
      );
    }
    for (const auto& source : sources) {
      if (token.cancelled()) {
        return Reply{};
      }
      if (!source.isNative()) {
        prepared->remoteTargets.push_back(
            std::make_unique<RemoteTarget>(RemoteTarget{
                .location = source,
                .name = *source.basename(),
            })
        );
        continue;
      }
      const std::filesystem::path path(*source.nativePath());
      const auto folder = path.parent_path().native();
      auto& directory = prepared->parents[folder];
      if (!directory) {
        directory = std::make_shared<Parent>(folder);
      }
      prepared->targets.push_back(std::make_unique<Target>(source, path.filename().native(), directory));
    }
    return Reply{.prepared = std::move(prepared), .results = {}, .finished = false};
  });
  return true;
}
bool luciole::TrashService::trash() {
  if (!canTrash()) {
    return false;
  }
  m_state->snapshot.status = TrashStatus::Trashing;
  State::launch(m_state, [owner = m_state, prepared = m_state->prepared](const CancelToken& token) {
    std::vector<Location> parentLocations;
    parentLocations.reserve(prepared->parents.size());
    for (const auto& [path, _] : prepared->parents) {
      parentLocations.push_back(Location::fromPath(path));
    }
    std::vector<Location> targetLocations;
    targetLocations.reserve(prepared->targets.size());
    for (const auto& target : prepared->targets) {
      targetLocations.push_back(target->location);
    }
    const auto parentMounts = openSystemMounts(parentLocations, token, true);
    const auto targetMounts = openSystemMounts(targetLocations, token, false);
    Reply reply{.prepared = {}, .results = {}, .finished = true};
    for (const auto& target : prepared->targets) {
      reply.results.push_back({target->location, TrashOutcome::Cancelled, {}});
    }
    for (const auto& target : prepared->remoteTargets) {
      reply.results.push_back({target->location, TrashOutcome::Cancelled, {}});
    }
    for (std::size_t index = 0; index < prepared->targets.size(); ++index) {
      if (token.cancelled()) {
        break;
      }
      const auto& target = *prepared->targets[index];
      auto& result = reply.results[index];
      try {
        const auto currentParent = checkedFd(::open(target.parent->path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
        if (!sameIdentity(statFd(target.parent->directory.get()), statFd(currentParent.get()))) {
          throwFileError(
              FileErrorKind::Changed, i18n::tr("operations.trash-service.containing-folder-changed-select-items-again")
          );
        }
        struct stat current{};
        if (::fstatat(target.parent->directory.get(), target.name.c_str(), &current, AT_SYMLINK_NOFOLLOW) != 0) {
          throwErrno(errno);
        }
        if (!sameIdentity(statFd(target.item.get()), current)) {
          throwFileError(
              FileErrorKind::Changed, i18n::tr("operations.trash-service.item-was-replaced-or-moved-select")
          );
        }
        if (token.cancelled()) {
          break;
        }
        GError* rawError = nullptr;
        if (g_file_trash(gioFile(target.location).get(), gioCancellable(token), &rawError)) {
          result.outcome = TrashOutcome::Trashed;
          registerNativeTrashRootOnSuccess(target);
        } else {
          const GErrorPtr error(rawError);
          auto failure = error ? fileError(*error)
                               : FileError{
                                     .kind = FileErrorKind::Other,
                                     .message = i18n::tr("operations.trash-service.could-not-move-item-to-trash")
                                 };
          if (error && error->domain == G_IO_ERROR && error->code == G_IO_ERROR_NOT_SUPPORTED) {
            try {
              trashViaFallback(target);
              result.outcome = TrashOutcome::Trashed;
            } catch (const std::exception&) {
              failure = currentFileError();
              if (failure.kind == luciole::FileErrorKind::Unsupported) {
                result.outcome = owner->handleStagingFailure(
                    token, target.location, target.name,
                    std::pair{S_ISDIR(current.st_mode), static_cast<std::uint64_t>(current.st_size)}, failure
                );
              }
            }
          }
          if (result.outcome != TrashOutcome::Trashed && result.outcome != TrashOutcome::Deleted) {
            result.error = std::move(failure);
            result.outcome =
                result.error->kind == FileErrorKind::Cancelled ? TrashOutcome::Cancelled : TrashOutcome::Failed;
          }
        }
      } catch (const std::exception&) {
        result.outcome = TrashOutcome::Failed;
        result.error = currentFileError();
      }
      owner->completed.fetch_add(1);
    }
    for (std::size_t index = 0; index < prepared->remoteTargets.size() && !token.cancelled(); ++index) {
      const auto& target = *prepared->remoteTargets[index];
      auto& result = reply.results[prepared->targets.size() + index];
      try {
        GError* rawError = nullptr;
        if (g_file_trash(gioFile(target.location).get(), gioCancellable(token), &rawError)) {
          result.outcome = TrashOutcome::Trashed;
        } else {
          const GErrorPtr error(rawError);
          auto failure = error ? fileError(*error)
                               : FileError{
                                     .kind = FileErrorKind::Other,
                                     .message = i18n::tr("operations.trash-service.could-not-move-item-to-trash")
                                 };
          if (error && error->domain == G_IO_ERROR && error->code == G_IO_ERROR_NOT_SUPPORTED) {
            try {
              trashRemoteViaFallback(target, token);
              result.outcome = TrashOutcome::Trashed;
            } catch (const std::exception&) {
              failure = currentFileError();
              if (failure.kind == luciole::FileErrorKind::Unsupported) {
                result.outcome =
                    owner->handleStagingFailure(token, target.location, target.name, std::nullopt, failure);
              }
            }
          }
          if (result.outcome != TrashOutcome::Trashed && result.outcome != TrashOutcome::Deleted) {
            result.error = std::move(failure);
            result.outcome =
                result.error->kind == FileErrorKind::Cancelled ? TrashOutcome::Cancelled : TrashOutcome::Failed;
          }
        }
      } catch (const std::exception&) {
        result.outcome = TrashOutcome::Failed;
        result.error = currentFileError();
      }
      owner->completed.fetch_add(1);
    }
    return reply;
  });
  return true;
}
