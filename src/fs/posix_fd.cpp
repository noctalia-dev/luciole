#include "fs/posix_fd.h"

#include "fs/file_error.h"
#include "i18n/i18n.h"

#include <atomic>
#include <cerrno>
#include <string>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/magic.h>
#include <sys/resource.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <utility>

luciole::Fd::~Fd() {
  if (m_fd >= 0) {
    ::close(m_fd);
  }
}

luciole::Fd::Fd(Fd&& other) noexcept : m_fd(std::exchange(other.m_fd, -1)) {}

luciole::Fd& luciole::Fd::operator=(Fd&& other) noexcept {
  if (this != &other) {
    if (m_fd >= 0) {
      ::close(m_fd);
    }
    m_fd = std::exchange(other.m_fd, -1);
  }
  return *this;
}

int luciole::Fd::close() { return ::close(std::exchange(m_fd, -1)); }

luciole::Fd luciole::checkedFd(int fd) {
  if (fd < 0) {
    throwErrno(errno);
  }
  return Fd(fd);
}

struct stat luciole::statFd(int fd) {
  struct stat value{};
  if (::fstat(fd, &value) != 0) {
    throwErrno(errno);
  }
  return value;
}

bool luciole::sameMount(int first, int second) {
  const auto mount = [](int fd) {
    struct statx value{};
    if (::statx(fd, "", AT_EMPTY_PATH | AT_SYMLINK_NOFOLLOW, STATX_MNT_ID, &value) != 0
        || (value.stx_mask & STATX_MNT_ID) == 0) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("permissions.fd.mount-boundary-unknown"));
    }
    return value.stx_mnt_id;
  };
  return mount(first) == mount(second);
}

bool luciole::sameIdentity(const struct stat& a, const struct stat& b) {
  return a.st_dev == b.st_dev && a.st_ino == b.st_ino && (a.st_mode & S_IFMT) == (b.st_mode & S_IFMT);
}

bool luciole::sameFileRevision(const struct stat& a, const struct stat& b) {
  return sameIdentity(a, b)
      // Directory index allocation can change without a namespace edit (for example on NTFS-3G).
      && (S_ISDIR(a.st_mode) || a.st_size == b.st_size)
      && a.st_mode == b.st_mode
      && a.st_uid == b.st_uid
      && a.st_gid == b.st_gid
      && a.st_nlink == b.st_nlink
      && a.st_mtim.tv_sec == b.st_mtim.tv_sec
      && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec
      && a.st_ctim.tv_sec == b.st_ctim.tv_sec
      && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

struct stat luciole::statUnlinked(int parent, int pinned, const struct stat& before) {
  struct statfs filesystem{};
  const bool nfs = ::fstatfs(parent, &filesystem) == 0 && filesystem.f_type == NFS_SUPER_MAGIC;
  struct stat after{};
  if (::fstat(pinned, &after) != 0) {
    // Some FUSE drivers discard an O_PATH handle with its last name; NFS drops removed folders.
    const bool removed = (nfs && errno == ESTALE && S_ISDIR(before.st_mode))
        || (filesystem.f_type == FUSE_SUPER_MAGIC
            && errno == ENOENT
            && (S_ISDIR(before.st_mode) || before.st_nlink == 1));
    if (!removed) {
      throwErrno(errno);
    }
    after = before;
    after.st_nlink = 0;
    return after;
  }
  if (nfs && after.st_nlink == before.st_nlink && after.st_nlink > 0) {
    after.st_nlink = S_ISDIR(after.st_mode) ? 0 : after.st_nlink - 1;
  }
  return after;
}

namespace {
  bool renameFlagUnsupported(int code) {
    return code == EINVAL || code == ENOSYS || code == EOPNOTSUPP || code == ENOTSUP;
  }

  // Creates an empty placeholder at a unique hidden name in `dir`, matching `directory` so a later rename can
  // replace it. Fills `name` and returns 0, or -1 with errno.
  int createSwapPlaceholder(int dir, bool directory, std::string& name) {
    static std::atomic<unsigned long> sequence{0};
    for (int attempt = 0; attempt < 128; ++attempt) {
      name = ".luciole-swap-" + std::to_string(::getpid()) + "-" +
             std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
      if (directory) {
        if (::mkdirat(dir, name.c_str(), 0700) == 0) {
          return 0;
        }
      } else {
        const int fd = ::openat(dir, name.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
        if (fd >= 0) {
          ::close(fd);
          return 0;
        }
      }
      if (errno != EEXIST) {
        return -1;
      }
    }
    errno = EEXIST;
    return -1;
  }
} // namespace

int luciole::renameNoReplace(int fromDir, const char* from, int toDir, const char* to) {
  if (::syscall(SYS_renameat2, fromDir, from, toDir, to, RENAME_NOREPLACE) == 0) {
    return 0;
  }
  const int code = errno;
  if (!renameFlagUnsupported(code)) {
    errno = code;
    return -1;
  }
  // Filesystems such as ntfs-3g, exFAT and FAT reject RENAME_NOREPLACE with EINVAL. Check the destination and use
  // a plain rename; the small check/rename race is unavoidable where the kernel offers no atomic primitive.
  struct stat existing{};
  if (::fstatat(toDir, to, &existing, AT_SYMLINK_NOFOLLOW) == 0) {
    errno = EEXIST;
    return -1;
  }
  if (errno != ENOENT) {
    return -1;
  }
  return ::renameat(fromDir, from, toDir, to);
}

int luciole::renameExchange(int fromDir, const char* from, int toDir, const char* to) {
  if (::syscall(SYS_renameat2, fromDir, from, toDir, to, RENAME_EXCHANGE) == 0) {
    return 0;
  }
  const int code = errno;
  if (!renameFlagUnsupported(code)) {
    errno = code;
    return -1;
  }
  // Emulate the exchange with three plain renames through a hidden placeholder, for filesystems that reject
  // RENAME_EXCHANGE. Failures attempt to leave both names as they were.
  struct stat target{};
  if (::fstatat(toDir, to, &target, AT_SYMLINK_NOFOLLOW) != 0) {
    return -1;
  }
  std::string temporary;
  if (createSwapPlaceholder(toDir, S_ISDIR(target.st_mode), temporary) != 0) {
    return -1;
  }
  if (::renameat(toDir, to, toDir, temporary.c_str()) != 0) {
    const int error = errno;
    (void)::unlinkat(toDir, temporary.c_str(), S_ISDIR(target.st_mode) ? AT_REMOVEDIR : 0);
    errno = error;
    return -1;
  }
  if (::renameat(fromDir, from, toDir, to) != 0) {
    const int error = errno;
    (void)::renameat(toDir, temporary.c_str(), toDir, to);
    errno = error;
    return -1;
  }
  if (::renameat(toDir, temporary.c_str(), fromDir, from) != 0) {
    const int error = errno;
    if (::renameat(toDir, to, fromDir, from) == 0) {
      (void)::renameat(toDir, temporary.c_str(), toDir, to);
    }
    errno = error;
    return -1;
  }
  return 0;
}

bool luciole::sameRenamedRevision(const struct stat& before, const struct stat& after, bool exchanged) {
  auto expected = before;
  expected.st_ctim = after.st_ctim;
  if (exchanged && S_ISDIR(before.st_mode)) {
    expected.st_mtim = after.st_mtim;
  }
  return sameFileRevision(expected, after);
}

void luciole::raiseFileDescriptorLimit() {
  struct rlimit limit{};
  if (::getrlimit(RLIMIT_NOFILE, &limit) == 0 && limit.rlim_cur < limit.rlim_max) {
    limit.rlim_cur = limit.rlim_max;
    (void)::setrlimit(RLIMIT_NOFILE, &limit);
  }
}
