#include "hp5_debug.h"
#include "hp5_recomp.h"
#include "hp5_framerate.h"
#include "hp5_input.h"
#include "hp5_options.h"
#include "menus.h"

#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <filesystem>
#include <string_view>

#include <rex/kernel/object/kernel_thread.h>
#include <rex/path_settings.h>
#include <rex/ppc/hook.h>
#include <rex/xam/input.h>
#include "generated/default/hp5_funcs.h"

namespace {

// The current story stage in the 45410819 / 1CA0ED5C executable.
constexpr u32 kStoryStage = 0x828C301C;
// The level table has two front-end entries followed by chapters 1..11.
constexpr u32 kChapterTable = 0x8273DA30;
constexpr u32 kChapterStride = 12;
thread_local u32 requested_entry = 0;
std::atomic_uint current_chapter{}, target_chapter{};
std::atomic_bool backup_failed{}, changing_level{};

// sub_822A14C0 skips forward while the *next* chapter's prerequisite is
// complete. On a rewind, remove only main-story milestones after the
// destination. The guest still computes the active quests and objectives.
struct StoryProgress {
  static constexpr u32 kGraph = kStoryStage - 5308;
  static constexpr u32 kFinished = kGraph + 5340;
  static constexpr u32 kDependencies = kGraph + 5368;
  static constexpr u32 kFirstGoal = kGraph + 6672;
  static constexpr u32 kNumGoals = 202;
  std::array<u32, 7> before{};

  bool Rewind(u8* base, u32 target) {
    const u32 start = REX_LOAD_U32(kFirstGoal + 4 * target);
    const u32 end = REX_LOAD_U32(kFirstGoal + 4 * hp5::kStoryChapters);
    if (start >= kNumGoals || !end || end >= kNumGoals) return false;
    std::bitset<kNumGoals> later;
    later.set(end);
    // A milestone can have several prerequisites, e.g. the DA members.
    for (u32 pass = 0; pass < kNumGoals; ++pass) {
      const auto old = later;
      for (u32 i = 0; i < 160; ++i) {
        const u32 required = REX_LOAD_U32(kDependencies + 8 * i);
        const u32 goal = REX_LOAD_U32(kDependencies + 8 * i + 4);
        if (required && required < kNumGoals && goal < kNumGoals && later[goal] &&
            required != start) later.set(required);
      }
      if (later == old) break;
    }
    const u32 next = REX_LOAD_U32(kFirstGoal + 4 * (target + 1));
    if (!next || next >= kNumGoals || !later[next]) return false;
    for (u32 i = 0; i < before.size(); ++i) {
      before[i] = REX_LOAD_U32(kFinished + 4 * i);
      u32 word = before[i];
      for (u32 bit = 0; bit < 32 && i * 32 + bit < kNumGoals; ++bit) {
        if (later[i * 32 + bit]) word &= ~(1u << bit);
      }
      REX_STORE_U32(kFinished + 4 * i, word);
    }
    return true;
  }
  void Restore(u8* base) const {
    for (u32 i = 0; i < before.size(); ++i) REX_STORE_U32(kFinished + 4 * i, before[i]);
  }
};

// The game may autosave or grant story achievements on a jump. Snapshot
// only HP5 profiles and the achievement file, never caches or older copies.
bool BackupProgress() {
  namespace fs = std::filesystem;
  try {
    const auto saves = REX_PATHS().user_root.Get();
    const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const auto destination = saves / "_backups" / ("chapter-" + std::to_string(stamp));
    if (!fs::exists(saves)) return true;
    for (const auto& entry : fs::directory_iterator(saves)) {
      if (entry.is_symlink() || !entry.is_directory()) continue;
      const auto name = entry.path().filename().string();
      if (name.size() != 16 || name.find_first_not_of("0123456789ABCDEFabcdef") != std::string::npos) continue;
      const auto data = entry.path() / "45410819";
      if (!fs::is_directory(data) || fs::is_symlink(data)) continue;
      fs::create_directories(destination / name);
      fs::copy(data, destination / name / "45410819",
               fs::copy_options::recursive | fs::copy_options::skip_symlinks);
    }
    const auto achievements = saves / "achievements" / "45410819.toml";
    if (fs::is_regular_file(achievements)) {
      fs::create_directories(destination / "achievements");
      fs::copy_file(achievements, destination / "achievements" / achievements.filename());
    }
    return true;
  } catch (const std::exception& e) {
    REXLOG_WARN("HP5: chapter backup failed: {}", e.what());
    return false;
  }
}

constexpr u32 kMovieActive = 0x828E9588;
constexpr u32 kCurrentPage = 0x8286C6A0;
constexpr u32 kPageNameOffset = 5;

// The conversation-camera audio command toggles between reverse shots.
// Check the live dialogue tracks instead. sub_821AB0B8 constructs 16 slots
// and sub_821AB1A0 assigns the first free one, which can change on reload.
bool InConversation(u8* base) {
  constexpr u32 tracks = 0x828E01E8;
  constexpr u32 owner = 0x828DF77C;
  for (u32 i = 0; i < 16; ++i) {
    const u32 slot = tracks + i * 120;
    if (REX_LOAD_U8(slot + 116) && REX_LOAD_U32(slot + 112) == owner) return true;
  }
  // The dialogue flag on the subtitle manager spans pauses between lines.
  // Ordinary voiceover during a pan only sets the visibility byte (+9).
  return REX_LOAD_U8(0x828DB8DA) != 0;
}

std::atomic<hp5::ChapterJump> jump{hp5::ChapterJump::Unavailable};

}  // namespace

namespace hp5 {

ChapterJump GetChapterJump() {
  return jump.load();
}

bool ChapterBackupFailed() { return backup_failed.load(); }

unsigned CurrentChapter() { return current_chapter.load(); }

void RequestChapter(unsigned destination) {
  if (destination < 1 || destination > kStoryChapters || destination == CurrentChapter()) return;
  target_chapter.store(destination);
  auto ready = ChapterJump::Ready;
  jump.compare_exchange_strong(ready, ChapterJump::Requested);
}

void ResetChapterJump() {
  changing_level.store(false);
  backup_failed.store(false);
  current_chapter.store(0);
  jump.store(ChapterJump::Unavailable);
}

}  // namespace hp5

// HP5's XamContentCreateEx wrapper. Only open requests for saved games,
// not new saves, enumeration, or failed attempts to open an empty slot.
REX_HOOK_RAW(sub_826891E8) {
  const auto disposition = ctx.r6.u32 & 0xf;
  const bool loading = ctx.r5.u32 && (disposition == 3 || disposition == 4) &&
                       REX_LOAD_U32(ctx.r5.u32 + 4) == 1;
  __imp__sub_826891E8(ctx, base);
  if (loading && (ctx.r3.u32 == 0 || ctx.r3.u32 == 997)) hp5::recomp::SaveLoaded();
}

// The transition routine takes the successor of the entry returned by the
// level lookup. Redirect that one lookup only, leaving the current save and
// the original stage intact until the engine actually commits the change.
REX_HOOK_RAW(sub_821AAD48) {
  if (requested_entry && ctx.lr == 0x8223A1EC) {
    ctx.r3.u64 = requested_entry - kChapterStride;
    requested_entry = 0;  // Nested transitions must use the real successor.
    return;
  }
  __imp__sub_821AAD48(ctx, base);
}

// During a forced chapter unload a voice can outlive its parameter queue.
// A stale queue points into immutable title code. Drop just that update,
// before either the cursor increment or the 16-byte command is written.
// Keep the surrounding mixer lock/unlock and all live channels intact.
REX_HOOK_RAW(sub_82482270) {
  if (changing_level.load(std::memory_order_relaxed)) {
    const u32 channel = ctx.r3.u32;
    if (!channel) return;
    const u32 queue = REX_LOAD_U32(channel + 4);
    if (!queue) return;
    const u32 command = REX_LOAD_U32(queue + 32) + REX_LOAD_U32(queue + 208);
    if (!command || (command >= REX_CODE_BASE && command < REX_CODE_BASE + REX_CODE_SIZE)) {
      return;
    }
  }
  __imp__sub_82482270(ctx, base);
}

REX_HOOK_RAW(sub_825899F8) {
  const u32 user = ctx.r3.u32;
  const u32 input_address = ctx.r4.u32;
  __imp__sub_825899F8(ctx, base);

  const auto* thread = rex::kernel::KernelThread::GetCallingThread();
  if (!thread || !thread->IsMainThread()) {
    return;
  }

  const u32 page = REX_LOAD_U32(kCurrentPage);
  const std::string_view page_name =
      page ? reinterpret_cast<const char*>(base + page + kPageNameOffset) : "";
  const u32 chapter = REX_LOAD_U32(kStoryStage);
  // 0x82415018 publishes the state. The other calls only probe the controller
  // and would consume relative mouse motion before gameplay sees it.
  if (ctx.lr == 0x82415018 && ctx.r3.u32 == 0 && input_address && user == 0) {
    auto* input = reinterpret_cast<rex::xam::X_INPUT_STATE*>(base + input_address);
    hp5::UpdateInput(*input, page_name);
    if (hp5::FilterAchievementButtons(input->gamepad.buttons)) {
      input->gamepad = {};
    }
  }

  hp5::SetFrameratePage(page_name);
  hp5::SetDialogueCamera(page_name == "9.0_Game" && !REX_LOAD_U8(kMovieActive) &&
                         InConversation(base));
  current_chapter.store(chapter);
  if (changing_level.load() && page_name == "9.0_Game" &&
      jump.load() == hp5::ChapterJump::Unavailable) changing_level.store(false);
  if (page_name != "9.0_Game" || !chapter || chapter > hp5::kStoryChapters ||
      REX_LOAD_U8(kMovieActive)) {
    jump.store(hp5::ChapterJump::Unavailable);
    return;
  }

  auto requested = hp5::ChapterJump::Requested;
  if (jump.compare_exchange_strong(requested, hp5::ChapterJump::Loading)) {
    const u32 target = target_chapter.load();
    const u32 entry = kChapterTable + (target - 1) * kChapterStride;
    if (!target || target > hp5::kStoryChapters || target == chapter ||
        REX_LOAD_U32(entry) != target || !REX_LOAD_U32(entry + 4)) {
      jump.store(hp5::ChapterJump::Ready);
      return;
    }
    backup_failed.store(!BackupProgress());
    if (backup_failed.load()) {
      jump.store(hp5::ChapterJump::Ready);
      return;
    }
    REXLOG_INFO("HP5: chapter request {} -> {}", chapter, target);
    // The guest must run with the thread's original register file.
    const PPCContext input_context = ctx;
    const u32 host_fpscr = ctx.fpscr.GetCSR();
    const rex::ScopeGuard restore_input([&] {
      requested_entry = 0;
      ctx = input_context;
      ctx.fpscr.SetCSR(host_fpscr);
    });
    StoryProgress progress;
    if (target < chapter && !progress.Rewind(base, target)) {
      REXLOG_WARN("HP5: unsupported story graph, cancelling chapter change");
      jump.store(hp5::ChapterJump::Ready);
      return;
    }
    changing_level.store(true);
    requested_entry = entry;
    sub_8223A1C8(ctx, base);
    const u32 destination = REX_LOAD_U32(kStoryStage);
    REXLOG_INFO("HP5: selected chapter: {}", destination);
    if (destination != target) {
      if (target < chapter) progress.Restore(base);
      changing_level.store(false);
      jump.store(hp5::ChapterJump::Ready);
      REXLOG_WARN("HP5: the game did not accept the chapter transition");
    }
  } else if (requested == hp5::ChapterJump::Unavailable) {
    jump.store(hp5::ChapterJump::Ready);
  }
}
