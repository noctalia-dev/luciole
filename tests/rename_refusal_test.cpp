#include "event_loop/glib_poll_source.h"
#include "fs/atomic_file.h"
#include "operations/create_service.h"
#include "operations/rename_service.h"
#include "operations/transfer_service.h"
#include "operations/transfer_writeback.h"
#include "test_check.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <print>
#include <string>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>

namespace {
  std::atomic<int> linkError{0};
}

// Model a fuseblk driver that also refuses hard links, independently of renameat2 support.
extern "C" int linkat(int fromfd, const char* from, int tofd, const char* to, int flags) noexcept(
    noexcept(::linkat(fromfd, from, tofd, to, flags))
) {
  if (const int error = linkError.load()) {
    errno = error;
    return -1;
  }
  return static_cast<int>(::syscall(SYS_linkat, fromfd, from, tofd, to, flags));
}

namespace {
  namespace fs = std::filesystem;

  struct Fixture {
    fs::path root;
    Fixture() {
      auto pattern = (fs::temp_directory_path() / "luciole-rename-refusal-XXXXXX").native();
      TEST_CHECK(::mkdtemp(pattern.data()) != nullptr);
      root = pattern;
    }
    ~Fixture() {
      std::error_code ignored;
      fs::remove_all(root, ignored);
    }
  };

  std::string read(const fs::path& path) {
    std::ifstream input(path);
    return {std::istreambuf_iterator<char>(input), {}};
  }

  luciole::Location location(const fs::path& path) { return luciole::Location::fromPath(path.native()); }

  class Pump {
  public:
    void until(const auto& done) {
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
      std::vector<pollfd> fds;
      while (!done()) {
        TEST_CHECK(std::chrono::steady_clock::now() < deadline);
        fds.clear();
        const auto first = m_source.addPollFds(fds);
        TEST_CHECK(::poll(fds.data(), fds.size(), 1) >= 0);
        m_source.dispatch(fds, first);
      }
    }

  private:
    GlibPollSource m_source;
  };

  void testCreateAndRename(Pump& pump) {
    Fixture f;
    luciole::CreateService create;
    TEST_CHECK(create.prepare(location(f.root), luciole::CreateKind::EmptyFile));
    pump.until([&] { return !create.busy(); });
    TEST_CHECK(create.create("item"));
    pump.until([&] { return !create.busy(); });
    TEST_CHECK(create.snapshot().status == luciole::CreateStatus::Error && !create.snapshot().receipt);
    TEST_CHECK(fs::is_empty(f.root));

    std::ofstream(f.root / "item") << "original";
    luciole::RenameService rename;
    TEST_CHECK(rename.prepare(location(f.root / "item")));
    pump.until([&] { return !rename.busy(); });
    TEST_CHECK(rename.rename("renamed"));
    pump.until([&] { return !rename.busy(); });
    TEST_CHECK(rename.snapshot().status == luciole::RenameStatus::Error && !rename.snapshot().receipt);
    TEST_CHECK(read(f.root / "item") == "original" && !fs::exists(f.root / "renamed"));
  }

  void testTransfer(
      Pump& pump, luciole::TransferAction action, bool replace, const luciole::transfer::WritebackOps& ops = {}
  ) {
    Fixture f;
    const auto source = f.root / "item";
    const auto destination = f.root / "destination";
    const auto target = destination / "item";
    fs::create_directory(destination);
    std::ofstream(source) << "incoming";
    if (replace) {
      std::ofstream(target) << "previous";
    }
    luciole::TransferService transfer(ops);
    TEST_CHECK(transfer.start({{location(source)}, location(destination), action}));
    if (replace) {
      pump.until([&] { return transfer.conflict() || !transfer.busy(); });
      const auto conflict = transfer.conflict();
      TEST_CHECK(conflict && transfer.resolve(conflict->id, luciole::TransferConflictChoice::Replace));
    }
    pump.until([&] { return !transfer.busy(); });
    TEST_CHECK(transfer.results().size() == 1 && transfer.results()[0].outcome == luciole::TransferOutcome::Failed);
    TEST_CHECK(!transfer.receipt() && !transfer.copyReceipt());
    TEST_CHECK(read(source) == "incoming");
    if (replace) {
      TEST_CHECK(read(target) == "previous");
      fs::remove(target);
    }
    TEST_CHECK(fs::is_empty(destination));
  }

  void testLinkedCopyHistory(Pump& pump, const luciole::transfer::WritebackOps& ops, bool application) {
    Fixture f;
    const auto source = f.root / "folder";
    const auto destination = f.root / "destination";
    fs::create_directories(source / "nested");
    fs::create_directory(destination);
    std::ofstream(source / "nested/data") << "payload";
    std::ofstream(f.root / "efi.zip") << "archive";
    luciole::TransferService transfer(ops);
    if (application) {
      transfer.useOperationHistory();
      // One publication fits the 16,384-entry budget. Counting staging too would exhaust it.
      for (int i = 0; i < 8192; ++i) {
        std::ofstream(source / std::to_string(i)).close();
      }
    }
    TEST_CHECK(transfer.start(
        {{location(f.root / "efi.zip"), location(source)}, location(destination), luciole::TransferAction::Copy}
    ));
    pump.until([&] { return !transfer.busy(); });
    TEST_CHECK(read(destination / "efi.zip") == "archive" && read(destination / "folder/nested/data") == "payload");
    TEST_CHECK(transfer.copyReceipt() && transfer.replayCopy(transfer.copyReceipt()));
    pump.until([&] { return !transfer.busy(); });
    TEST_CHECK(fs::is_empty(destination) && transfer.copyReceipt());
    TEST_CHECK(read(f.root / "efi.zip") == "archive" && read(source / "nested/data") == "payload");
  }

  void testRefusedFolderLinks(Pump& pump, const luciole::transfer::WritebackOps& ops) {
    Fixture f;
    const auto source = f.root / "folder";
    fs::create_directories(source / "nested/empty");
    std::ofstream(source / "nested/data") << "payload";
    for (const int error : {EPERM, EOPNOTSUPP}) {
      const auto destination = f.root / std::to_string(error);
      fs::create_directory(destination);
      luciole::TransferService transfer(ops);
      linkError = error;
      TEST_CHECK(transfer.start({{location(source)}, location(destination), luciole::TransferAction::Copy}));
      pump.until([&] { return !transfer.busy(); });
      linkError = 0;
      const auto& result = transfer.results().front();
      TEST_CHECK(result.outcome == luciole::TransferOutcome::Failed && result.retryable);
      TEST_CHECK(result.error && result.error->kind == luciole::FileErrorKind::Unsupported);
      TEST_CHECK(!result.destination && !transfer.copyReceipt() && fs::is_empty(destination));
      TEST_CHECK(read(source / "nested/data") == "payload");
      TEST_CHECK(transfer.retryFailed());
      pump.until([&] { return !transfer.busy(); });
      TEST_CHECK(transfer.results().front().outcome == luciole::TransferOutcome::Copied);
      TEST_CHECK(read(destination / "folder/nested/data") == "payload");
    }
  }

  void testFuseBlockCopy(Pump& pump) {
    Fixture f;
    const auto source = f.root / "efi.zip";
    const auto destination = f.root / "destination";
    fs::create_directory(destination);
    std::ofstream(source) << "incoming";
    struct statx mount{};
    TEST_CHECK(::statx(AT_FDCWD, destination.c_str(), AT_STATX_DONT_SYNC, STATX_MNT_ID, &mount) == 0);
    luciole::transfer::WritebackOps ops{.mountinfo = [&] {
      return std::format("{} 1 7:0 / /media/DATA rw - fuseblk /dev/loop0 rw\n", mount.stx_mnt_id);
    }};
    testTransfer(pump, luciole::TransferAction::Copy, true, ops);
    testTransfer(pump, luciole::TransferAction::Move, false, ops);
    testRefusedFolderLinks(pump, ops);
    testLinkedCopyHistory(pump, ops, false);
    testLinkedCopyHistory(pump, ops, true);
    luciole::TransferService transfer(ops);
    transfer.useOperationHistory();
    const auto copy = [&](const fs::path& input) {
      TEST_CHECK(transfer.start({{location(input)}, location(destination), luciole::TransferAction::Copy}));
      pump.until([&] { return !transfer.busy(); });
      TEST_CHECK(transfer.results().front().outcome == luciole::TransferOutcome::Copied);
      TEST_CHECK(!transfer.results().front().error && transfer.copyReceipt());
    };
    const auto undo = [&] {
      TEST_CHECK(transfer.replayCopy(transfer.copyReceipt()));
      pump.until([&] { return !transfer.busy(); });
      TEST_CHECK(fs::is_empty(destination));
    };
    copy(source);
    const auto target = destination / "efi.zip";
    TEST_CHECK(read(target) == "incoming" && !fs::equivalent(source, target) && fs::hard_link_count(target) == 1);
    undo();
    const auto folder = f.root / "folder";
    fs::create_directories(folder / "nested/empty");
    std::ofstream(folder / "nested/data") << "payload";
    copy(folder);
    TEST_CHECK(read(destination / "folder/nested/data") == "payload");
    TEST_CHECK(fs::is_empty(destination / "folder/nested/empty"));
    undo();
    copy(folder);
    const auto added = destination / "folder/nested/added";
    std::ofstream(added) << "external";
    TEST_CHECK(transfer.replayCopy(transfer.copyReceipt()));
    pump.until([&] { return !transfer.busy(); });
    TEST_CHECK(transfer.results().front().error && transfer.historyRetired());
    TEST_CHECK(read(added) == "external" && read(destination / "folder/nested/data") == "payload");

    // Another writer claims the name while Luciole is still staging the file.
    ops.closeFd = [&](luciole::Fd& file) {
      std::ofstream(target) << "other writer";
      return file.close();
    };
    luciole::TransferService racing(ops);
    TEST_CHECK(racing.start({{location(source)}, location(destination), luciole::TransferAction::Copy}));
    pump.until([&] { return racing.conflict() || !racing.busy(); });
    const auto conflict = racing.conflict();
    TEST_CHECK(conflict && racing.resolve(conflict->id, luciole::TransferConflictChoice::KeepBoth));
    pump.until([&] { return !racing.busy(); });
    TEST_CHECK(racing.results().front().outcome == luciole::TransferOutcome::Copied);
    TEST_CHECK(read(target) == "other writer" && read(destination / "efi (1).zip") == "incoming");
    TEST_CHECK(read(source) == "incoming");
  }

  void testPrivateFileCreation() {
    Fixture f;
    const auto path = f.root / "settings.toml";
    const auto result =
        luciole::updateTextFileAtomic(path, [](const auto&) -> std::expected<std::optional<std::string>, std::string> {
          return "new";
        });
    TEST_CHECK(result.state == luciole::AtomicWriteState::NotCommitted && !result.error.empty());
    TEST_CHECK(!fs::exists(path));
  }
} // namespace

int main() {
  try {
    Pump pump;
    testCreateAndRename(pump);
    testFuseBlockCopy(pump);
    for (const auto action : {luciole::TransferAction::Copy, luciole::TransferAction::Move}) {
      testTransfer(pump, action, false);
      testTransfer(pump, action, true);
    }
    testPrivateFileCreation();
    std::println("rename refusal checks passed");
    return 0;
  } catch (const std::exception& error) {
    std::println(stderr, "rename refusal test: {}", error.what());
    return 1;
  }
}
