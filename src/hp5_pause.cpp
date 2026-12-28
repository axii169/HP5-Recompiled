#include "hp5_ui_text.h"
#include <rex/filesystem/xdbf.h>
#include <rex/kernel/types/content.h>
#include "hp5_pause.h"

#include <bit>
#include <cstring>
#include <string_view>

#include <rex/app/app.h>
#include <rex/kernel/guest_allocator.h>
#include <rex/kernel/guest_memory.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/midasm.h>
#include <rex/xam/achievement_manager.h>

#include "generated/default/hp5_funcs.h"
#include "menus.h"

namespace {

constexpr u32 kPauseMenu = 0x828AAFE0;
constexpr u32 kPauseDialogState = kPauseMenu + 144;
constexpr u32 kFormerMainMenuButton = kPauseMenu + 2528;
constexpr u32 kLastOriginalRow = 6;
constexpr u32 kSelectionMarker = kPauseMenu + 2736;
constexpr u32 kCurrentPage = 0x8286C6A0;
constexpr u32 kLabelSize = 160;
constexpr u32 kButtonSize = 208;
constexpr u32 kLabelVtable = 0x8209D570;
constexpr u32 kButtonVtable = 0x820B5EB8;
constexpr u32 kPauseVtable = 0x820B58C8;
constexpr u32 kButtonOwnerTypeOffset = 160;
constexpr u32 kInactiveColor = 0xFF205166;
constexpr u32 kActiveColor = 0xF3F3F3F3;
constexpr u32 kQuitDialog = 2;

u32 quit_label;
u32 quit_button;
u32 quit_text;
u32 achievements_text;
bool quit_registered;
bool quit_confirmation;
rex::xam::IAchievementManager* achievement_manager;
rex::ui::IUISystem* pause_ui;
rex::kernel::TitleRuntime* pause_title;
bool russian_pause;

enum class RowBuild { Original, Quit, Finished };
thread_local RowBuild row_build = RowBuild::Finished;

void StoreWord(void* destination, u32 value) {
  const u32 big_endian = std::byteswap(value);
  std::memcpy(destination, &big_endian, sizeof(big_endian));
}

bool IsPausePage(u8* base) {
  const u32 page = REX_LOAD_U32(kCurrentPage);
  return page && std::string_view(reinterpret_cast<const char*>(base + page + 5)) == "10.0_Paused";
}

}  // namespace

rex::Result<void> hp5::PreparePauseMenu(rex::kernel::TitleRuntime& title, rex::ui::IUISystem& ui,
                                       bool russian) {
  const std::u16string_view quit_title = russian ? u"Выйти из игры" : hp5::text::Label(u"Quit Game");
  const std::u16string_view achievements_title = russian ? u"Достижения" : hp5::text::Label(u"Achievements");
  constexpr u32 quit_offset = kLabelSize + kButtonSize;
  const u32 achievements_offset = quit_offset + (quit_title.size() + 1) * 2;
  const u32 bytes = achievements_offset + (achievements_title.size() + 1) * 2;
  auto allocation = title.GetGuestWorkspace().Allocate(bytes, true);
  if (!allocation) {
    return rex::Err(allocation.error());
  }
  auto memory = title.GetGuestMemory().GetWritableSpan(*allocation, bytes);
  if (!memory) {
    return rex::Err(memory.error());
  }
  auto* data = memory->data();
  StoreWord(data, kLabelVtable);
  StoreWord(data + kLabelSize, kButtonVtable);
  StoreWord(data + kLabelSize + kButtonOwnerTypeOffset, kPauseVtable);
  const auto store_text = [&](u32 offset, std::u16string_view text) {
    for (u32 i = 0; i < text.size(); ++i) {
      data[offset + i * 2] = static_cast<std::byte>(text[i] >> 8);
      data[offset + i * 2 + 1] = static_cast<std::byte>(text[i] & 0xFF);
    }
  };
  store_text(quit_offset, quit_title);
  store_text(achievements_offset, achievements_title);
  quit_label = *allocation;
  quit_button = quit_label + kLabelSize;
  quit_text = *allocation + quit_offset;
  achievements_text = *allocation + achievements_offset;
  quit_registered = false;
  quit_confirmation = false;
  achievement_manager = &title.GetAchievementManager();
  if (russian) {
    auto achievements = achievement_manager->ListAchievements();
    LocalizeAchievementCatalog(achievements);
    achievement_manager->ReplaceAchievements(std::move(achievements));
  } else if (hp5::text::active >= 0) {
    using Language = rex::kernel::XLanguage;
    constexpr Language langs[]{Language::kGerman, Language::kFrench, Language::kSpanish, Language::kItalian};
    const auto language = langs[hp5::text::active];
    auto db = title.GetTitleXDBF();
    if (db && db->GetSupportedLanguage(language) == language) {
      auto achievements = achievement_manager->ListAchievements();
      for (const auto& entry : db->GetAchievements()) {
        for (auto& a : achievements) {
          if (a.id != entry.id) continue;
          auto use = [&](auto& field, u16 key) {
            auto value = db->GetStringTableEntry(language, key);
            if (!value.empty()) field = std::move(value);
          };
          use(a.label, entry.label_id);
          use(a.description, entry.description_id);
          use(a.unachieved_description, entry.unachieved_id);
        }
      }
      achievement_manager->ReplaceAchievements(std::move(achievements));
    }
  }
  pause_ui = &ui;
  pause_title = &title;
  russian_pause = russian;
  return rex::Ok();
}

rex::xam::IAchievementManager* hp5::GetDebugAchievementManager() {
  if (!pause_title || !pause_title->IsRunning()) {
    return nullptr;
  }
  return achievement_manager;
}

REX_HOOK_RAW(sub_82212C00) {
  if (ctx.r3.u32 == kPauseMenu && quit_button) {
    row_build = RowBuild::Original;
  }
  const rex::ScopeGuard finish([] { row_build = RowBuild::Finished; });
  __imp__sub_82212C00(ctx, base);
}

REX_MIDASM_HOOK(CompactHp5PauseRows, (PPCRegister& spacing)) {
  if (row_build == RowBuild::Original) {
    spacing.f64 *= 0.91;
  }
}
REX_MIDASM_AT(CompactHp5PauseRows, 0x822130C8, after, f25);

// Run the native Main Menu row builder a second time at the next vertical
// position. Reuse its stack descriptors and redirect its two guest objects.
REX_MIDASM_BRANCH(AppendHp5PauseQuit, (PPCRegister& row)) {
  if (row.u32 != kLastOriginalRow + 1) {
    return false;
  }
  if (row_build == RowBuild::Original) {
    row_build = RowBuild::Quit;
    row.u64 = kLastOriginalRow;
    return true;
  }
  if (row_build == RowBuild::Quit) {
    quit_registered = true;
    row_build = RowBuild::Finished;
  }
  return false;
}
REX_MIDASM_AT(AppendHp5PauseQuit, 0x822134C4, before, 0x82213184, r24);

REX_MIDASM_HOOK(SetHp5PauseExtraLabels, (PPCRegister& label, u8* descriptor, u32 row)) {
  u32 text = 0;
  if (row_build == RowBuild::Quit) {
    label.u64 = quit_label;
    text = quit_text;
  } else if (row_build == RowBuild::Original && row == kLastOriginalRow) {
    text = achievements_text;
  }
  if (text) {
    StoreWord(descriptor + 64, text);
    StoreWord(descriptor + 80, text);
    StoreWord(descriptor + 84, static_cast<u32>(-1));
  }
}
REX_MIDASM_AT(SetHp5PauseExtraLabels, 0x822133C8, after, r29, r4, r24);

REX_MIDASM_HOOK(UseHp5PauseQuitButton, (PPCRegister& button)) {
  if (row_build == RowBuild::Quit) {
    button.u64 = quit_button;
  }
}
REX_MIDASM_AT(UseHp5PauseQuitButton, 0x82213464, after, r30);

REX_HOOK_RAW(sub_82213E00) {
  const bool selected = ctx.r4.u32 == quit_button;
  __imp__sub_82213E00(ctx, base);
  if (!quit_registered) {
    return;
  }
  const auto result = ctx;
  const auto fpscr = ctx.fpscr.GetCSR();
  const rex::ScopeGuard restore([&] {
    ctx = result;
    ctx.fpscr.SetCSR(fpscr);
  });
  if (selected) {
    ctx.r3.u64 = kSelectionMarker;
    ctx.r4.u64 = quit_button;
    ctx.r5.u64 = 0;
    sub_8233A118(ctx, base);
  }
  ctx.r3.u64 = quit_label;
  ctx.r4.u64 = selected ? kActiveColor : kInactiveColor;
  ctx.r5.u64 = 1;
  REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(REX_LOAD_U32(quit_label) + 16));
}

REX_HOOK_RAW(sub_82213B50) {
  if (quit_registered && IsPausePage(base)) {
    if (ctx.r4.u32 == kFormerMainMenuButton) {
      if (!quit_confirmation) {
        auto achievements = achievement_manager->ListAchievements();
        for (auto& achievement : achievements) {
          achievement.unlocked = achievement_manager->IsUnlocked(achievement.id);
        }
        hp5::ShowAchievements(*pause_ui, std::move(achievements), pause_title->GetTitleXDBF(), russian_pause);
      }
      return;
    }
    if (ctx.r4.u32 == quit_button) {
      // The native Main Menu action opens the localized unsaved-progress prompt.
      ctx.r4.u64 = kFormerMainMenuButton;
      __imp__sub_82213B50(ctx, base);
      quit_confirmation = REX_LOAD_U32(kPauseDialogState) == kQuitDialog;
      return;
    }
  }
  __imp__sub_82213B50(ctx, base);
}

// The native pause update reaches this block only when the player chose Yes.
REX_MIDASM_BRANCH(ConfirmHp5Quit, ()) {
  if (!quit_confirmation) {
    return false;
  }
  rex::app::RequestShutdown(0);
  return true;
}
REX_MIDASM_AT(ConfirmHp5Quit, 0x82213AB4, before, 0x822139A8);

REX_MIDASM_HOOK(ResetHp5QuitConfirmation, ()) {
  quit_confirmation = false;
}
REX_MIDASM_AT(ResetHp5QuitConfirmation, 0x822139A8, before);
