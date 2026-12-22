#include "event_loop/glib_poll_source.h"
#include "fs/atomic_file.h"
#include "operations/create_service.h"
#include "operations/rename_service.h"
#include "operations/transfer_service.h"
#include "test_check.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <print>
#include <string>
#include <vector>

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
    TEST_CHECK(create.snapshot().status == luciole::CreateStatus::Succeeded);
    TEST_CHECK(fs::exists(f.root / "item"));
    TEST_CHECK(::unlink((f.root / "item").c_str()) == 0);

    std::ofstream(f.root / "item") << "original";
    luciole::RenameService rename;
    TEST_CHECK(rename.prepare(location(f.root / "item")));
    pump.until([&] { return !rename.busy(); });
    TEST_CHECK(rename.rename("renamed"));
    pump.until([&] { return !rename.busy(); });
    TEST_CHECK(rename.snapshot().status == luciole::RenameStatus::Succeeded);
    TEST_CHECK(!fs::exists(f.root / "item") && read(f.root / "renamed") == "original");
  }

  void testTransfer(Pump& pump, luciole::TransferAction action, bool replace) {
    Fixture f;
    const auto source = f.root / "item";
    const auto destination = f.root / "destination";
    const auto target = destination / "item";
    fs::create_directory(destination);
    std::ofstream(source) << "incoming";
    if (replace) {
      std::ofstream(target) << "previous";
    }
    luciole::TransferService transfer;
    TEST_CHECK(transfer.start({{location(source)}, location(destination), action}));
    if (replace) {
      pump.until([&] { return transfer.conflict() || !transfer.busy(); });
      const auto conflict = transfer.conflict();
      TEST_CHECK(conflict && transfer.resolve(conflict->id, luciole::TransferConflictChoice::Replace));
    }
    pump.until([&] { return !transfer.busy(); });
    const auto expected = action == luciole::TransferAction::Copy ? luciole::TransferOutcome::Copied
                                                                  : luciole::TransferOutcome::Moved;
    TEST_CHECK(transfer.results().size() == 1 && transfer.results()[0].outcome == expected);
    TEST_CHECK(read(target) == "incoming");
    if (action == luciole::TransferAction::Copy) {
      TEST_CHECK(read(source) == "incoming");
    } else {
      TEST_CHECK(!fs::exists(source));
    }
  }

  void testPrivateFileCreation() {
    Fixture f;
    const auto path = f.root / "settings.toml";
    const auto result =
        luciole::updateTextFileAtomic(path, [](const auto&) -> std::expected<std::optional<std::string>, std::string> {
          return "new";
        });
    TEST_CHECK(result.state == luciole::AtomicWriteState::Durable && result.error.empty());
    TEST_CHECK(read(path) == "new");
  }
} // namespace

int main() {
  try {
    Pump pump;
    testCreateAndRename(pump);
    for (const auto action : {luciole::TransferAction::Copy, luciole::TransferAction::Move}) {
      testTransfer(pump, action, false);
      testTransfer(pump, action, true);
    }
    testPrivateFileCreation();
    std::println("rename fallback checks passed");
    return 0;
  } catch (const std::exception& error) {
    std::println(stderr, "rename refusal test: {}", error.what());
    return 1;
  }
}
