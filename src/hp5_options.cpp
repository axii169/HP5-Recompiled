#include "hp5_ui_text.h"
#include "hp5_options.h"
#include "hp5_input.h"
#include <atomic>
#include <bit>

#ifdef _WIN32
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <span>
#include <string>
#include <string_view>

#include <rex/kernel/guest_allocator.h>
#include <rex/kernel/guest_memory.h>
#include <rex/kernel/title_runtime.h>
#include <rex/path_settings.h>
#include <rex/ppc/midasm.h>
#include <rex/settings_registry.h>

#include "generated/default/hp5_funcs.h"

namespace {

struct Choice {
  std::u16string_view label;
  std::string_view value;
  std::string_view second_value{};
  std::u16string_view russian_label{};
};

constexpr Choice kWindowSizes[]{
    {u"Default", "0", "0", u"По умолчанию"}, {u"1280 x 720", "1280", "720"},
    {u"1600 x 900", "1600", "900"}, {u"1920 x 1080", "1920", "1080"},
    {u"2560 x 1440", "2560", "1440"}, {u"3840 x 2160", "3840", "2160"},
    {u"Fullscreen", "", {}, u"Полный экран"},
};
constexpr Choice kRenderSizes[]{
    {{}, "1", "1"}, {{}, "2", "2"}, {{}, "3", "3"},
};
constexpr Choice kAntialiasing[]{{u"Off", "none", {}, u"Выкл."},
                                  {u"FXAA", "fxaa"}, {u"SMAA", "smaa"},
                                  {u"FSR 3.1 Native", "fsr_native"}, {u"DLAA", "dlaa"}};
constexpr Choice kVSync[]{{u"Off", "false", {}, u"Выкл."}, {u"On", "true", {}, u"Вкл."}};
constexpr Choice kFrameLimits[]{{u"Off", "0", {}, u"Выкл."}, {u"30 FPS", "30"}, {u"60 FPS", "60"}};
constexpr Choice kVoices[]{{u"English", "en", {}, u"Английский"},
                              {u"Russian", "ru", {}, u"Русский"}};
constexpr Choice kLanguages[]{
    kVoices[0], kVoices[1], {u"Deutsch", "de", {}, u"Немецкий"},
    {u"Français", "fr", {}, u"Французский"}, {u"Español", "es", {}, u"Испанский"},
    {u"Italiano", "it", {}, u"Итальянский"}};
static_assert(std::size(kLanguages) <= std::size(kWindowSizes));

constexpr std::string_view kCustomWidgets[]{"HP5Antialiasing", "HP5TextLanguage", "HP5VoiceLanguage", "HP5Bloom", "HP5GTAO", "HP5Rumble", "HP5Depth", "HP5Grade"};
constexpr u32 kCustomSlots[]{14, 19, 20, 12, 13, 11, 8, 10};

struct Row {
  std::u16string_view label;
  std::u16string_view russian_label;
  u32 widget_name;
  u32 slot;
  std::string_view setting;
  std::string_view second_setting;
  std::span<const Choice> choices;
};

// Options leaves the original video-page slots unoccupied.
constexpr Row kRows[]{
    {u"Window resolution", u"Разрешение окна", 0x820BD0B4, 15, "ui.window_width", "ui.window_height", kWindowSizes},
    {u"Render resolution", u"Разрешение рендера", 0x820BD0C8, 16, "gpu.resolution_scale_x", "gpu.resolution_scale_y", kRenderSizes},
    {u"Antialiasing", u"Сглаживание", 0, 14, "gpu.xenos.swap_post_effect", {}, kAntialiasing},
    {u"Bloom", u"Свечение (Bloom)", 0, 12, "hp5.bloom", {}, kVSync},
    {u"GTAO", u"Затенение (GTAO)", 0, 13, "hp5.gtao", {}, kVSync},
    {u"Depth of field", u"Глубина резкости", 0, 8, "hp5.depth_of_field", {}, kVSync},
    {u"Color grading", u"Цвета как в фильме", 0, 10, "hp5.color_grading", {}, kVSync},
    {u"VSync", u"Верт. синхронизация", 0x820BD0D0, 17, "gpu.vsync", {}, kVSync},
    {u"FPS limit", u"Лимит FPS", 0x820BD0E8, 18, "gpu.frame_limit", {}, kFrameLimits},
    {u"Vibration", u"Вибрация", 0, 11, "hid.vibration", {}, kVSync},
    {u"Text (restart)", u"Текст (перезапуск)", 0, 19, "hp5.text_language", {}, kLanguages},
    {u"Voice (restart)", u"Озвучка (перезапуск)", 0, 20, "hp5.voice_language", {}, kVoices},
};

constexpr u32 kWindowRow = 0;
constexpr u32 kRenderRow = 1;
constexpr u32 kFullscreenChoice = std::size(kWindowSizes) - 1;
constexpr u32 kAARow = 2;
constexpr u32 kUnmappedSlot = 21;
bool smaa_supported;
constexpr u32 kWidgetStride = 1584;
constexpr u32 kOptionStride = 12;
constexpr u32 kChoiceIndexOffset = 456;
constexpr u32 kSavedChoiceIndexOffset = 452;
constexpr u32 kChoiceCountOffset = 448;
constexpr u32 kValueTextOffset = 976;
constexpr u32 kTextBytes = 48;
constexpr u32 kCurrentPage = 0x8286C6A0;

struct RowText {
  u32 label;
  std::array<u32, std::size(kWindowSizes)> choices;
};

std::array<RowText, std::size(kRows)> text_addresses{};
std::array<u32, std::size(kCustomWidgets)> custom_widgets{};
thread_local bool building_options = false;
thread_local u32 active_row = std::size(kRows);
thread_local u32 options_menu = 0;

std::string SettingText(std::string_view key) {
  if (!key.empty()) {
    if (const auto entry = REX_SETTINGS().Find(key)) {
      return (*entry)->GetText();
    }
  }
  return {};
}

u32 FindRow(u32 slot) {
  return static_cast<u32>(std::ranges::find(kRows, slot, &Row::slot) - std::begin(kRows));
}


std::atomic_bool bloom_enabled{true};
void ApplyWorldSettings() {
  const bool bloom = SettingText("hp5.bloom") != "false";
#ifdef _WIN32
  if (auto module = GetModuleHandleW(L"rexgpu-xenos-d3d12.dll")) {
    auto set = reinterpret_cast<void (*)(unsigned)>(GetProcAddress(module, "Hp5SetGTAO"));
    if (set) set(SettingText("hp5.gtao") == "true");
    auto post = reinterpret_cast<void (*)(unsigned)>(GetProcAddress(module, "Hp5SetPost"));
    if (post && smaa_supported) {
      post((SettingText("hp5.depth_of_field") == "true" ? 2u : 0u) |
           (SettingText("hp5.color_grading") == "true" ? 8u : 0u));
    }
  }
#endif
  bloom_enabled.store(bloom, std::memory_order_relaxed);
}

unsigned aa_caps = 0;
unsigned NativeCaps() {
#ifdef _WIN32
  if (auto module = GetModuleHandleW(L"rexgpu-xenos-d3d12.dll")) {
    auto query = reinterpret_cast<unsigned (*)()>(GetProcAddress(module, "Hp5NativeAA"));
    if (query) return query() & 3u;
  }
#endif
  return 0;
}

u32 ChoiceSlot(u32 row, u32 index) {
  return row == kAARow && index == 3 && aa_caps == 2 ? 4 : index;
}

size_t ChoiceCount(u32 row) {
#ifdef HP5_PORTABLE
  if (kRows[row].setting == "hp5.text_language" || kRows[row].setting == "hp5.voice_language") return 1;
#endif
  if (!smaa_supported) {
    if (kRows[row].setting == "hp5.gtao" || kRows[row].slot <= 10) return 1;
  }
  if (row != kAARow) return kRows[row].choices.size();
  return smaa_supported ? 3 + (aa_caps & 1) + (aa_caps >> 1) : 2;
}

u32 ReadChoice(u32 row_index) {
  const auto& row = kRows[row_index];
  if (row_index == kWindowRow) {
    const auto mode = SettingText("hp5.window_mode");
    if (mode == "fullscreen" || (mode.empty() && SettingText("ui.fullscreen") == "true")) {
      return kFullscreenChoice;
    }
  }
  auto value = SettingText(row.setting);
  if (row.setting.starts_with("hp5.") && value.empty()) {
    value = SettingText("hp5.language");
  }
  if (row_index == kAARow && value == "fxaa_extreme") return 1;
  if (row.setting == "gpu.frame_limit") {
    double limit = 0;
    std::from_chars(value.data(), value.data() + value.size(), limit);
    return limit == 30 ? 1 : limit == 60 ? 2 : 0;
  }
  const auto second_value = SettingText(row.second_setting);
  for (u32 index = 0; index < ChoiceCount(row_index); ++index) {
    const auto& choice = row.choices[ChoiceSlot(row_index, index)];
    if (value == choice.value && second_value == choice.second_value) {
      return index;
    }
  }
  return 0;
}

rex::Result<void> SetChoice(u32 row_index, u32 index) {
  auto& settings = REX_SETTINGS();
  const auto& row = kRows[row_index];
  const auto& choice = row.choices[ChoiceSlot(row_index, index)];
  if (row_index == kWindowRow) {
    const bool fullscreen = index == kFullscreenChoice;
    REX_TRY_VOID(settings.SetText("ui.fullscreen", fullscreen ? "true" : "false"));
    REX_TRY_VOID(settings.SetText("hp5.window_mode", fullscreen ? "fullscreen" : "windowed"));
  }
  if (row_index != kWindowRow || index != kFullscreenChoice) {
    REX_TRY_VOID(settings.SetText(row.setting, choice.value));
    if (!row.second_setting.empty()) {
      REX_TRY_VOID(settings.SetText(row.second_setting, choice.second_value));
    }
  }
  return rex::Ok();
}

bool IsOptionsPage(u8* base) {
  const auto page = REX_LOAD_U32(kCurrentPage);
  const std::string_view name = page ? reinterpret_cast<const char*>(base + page + 5) : "";
  return name == "5.0_Options" || name == "Ingame_Options";
}

void SetDescriptorText(u8* base, u32 descriptor, u32 text) {
  REX_STORE_U32(descriptor + 80, text);
  REX_STORE_U32(descriptor + 84, static_cast<u32>(-1));
}

void UpdateValueText(u8* base, u32 menu, u32 row, u32 index) {
  const u32 value = menu + kRows[row].slot * kWidgetStride + kValueTextOffset;
  REX_STORE_U32(value, text_addresses[row].choices[ChoiceSlot(row, index)]);
  REX_STORE_U32(value + 4, 0);
  REX_STORE_U32(value + 8, static_cast<u32>(-1));
}

}  // namespace

void hp5::SetDialogueCamera(bool active) {
#ifdef _WIN32
  static const auto set = []() -> void (*)(unsigned) {
    auto gpu = GetModuleHandleW(L"rexgpu-xenos-d3d12.dll");
    return gpu ? reinterpret_cast<void (*)(unsigned)>(GetProcAddress(gpu, "Hp5SetDialogueCamera"))
               : nullptr;
  }();
  if (set) set(active);
#endif
}

rex::Result<void> hp5::PrepareOptions(rex::kernel::TitleRuntime& title, rex::VideoMode video_mode,
                                     bool russian, bool supports_smaa) {
  smaa_supported = supports_smaa;
  ApplyWorldSettings();
  hp5::PrepareGlyphs(title);
  constexpr auto text_bytes = kTextBytes * std::size(kRows) * (std::size(kWindowSizes) + 1);
  constexpr auto total_bytes = text_bytes + [] {
    size_t bytes = 0;
    for (const auto name : kCustomWidgets) bytes += name.size() + 1;
    return bytes;
  }();
  auto address = title.GetGuestWorkspace().Allocate(total_bytes, true);
  if (!address) {
    return rex::Err(address.error());
  }
  auto storage = title.GetGuestMemory().GetWritableSpan(*address, total_bytes);
  if (!storage) {
    return rex::Err(storage.error());
  }
  u32 offset = 0;
  const auto write_text = [&](std::u16string_view text) {
    const auto text_address = *address + offset;
    for (u32 i = 0; i < text.size(); ++i) {
      (*storage)[offset + i * 2] = static_cast<std::byte>(text[i] >> 8);
      (*storage)[offset + i * 2 + 1] = static_cast<std::byte>(text[i] & 0xFF);
    }
    offset += kTextBytes;
    return text_address;
  };
  for (u32 i = 0; i < std::size(kRows); ++i) {
    text_addresses[i].label = write_text(russian ? kRows[i].russian_label : hp5::text::Label(kRows[i].label));
    for (u32 j = 0; j < kRows[i].choices.size(); ++j) {
      if (i == kRenderRow) {
        const u32 scale = j + 1;
        const auto dimensions = std::format("{} x {}", video_mode.width * scale, video_mode.height * scale);
        text_addresses[i].choices[j] = write_text(std::u16string(dimensions.begin(), dimensions.end()));
      } else {
        const auto& choice = kRows[i].choices[j];
        text_addresses[i].choices[j] = write_text(russian && !choice.russian_label.empty()
                                                    ? choice.russian_label : hp5::text::Label(choice.label));
      }
    }
  }
  offset = text_bytes;
  for (u32 i = 0; i < std::size(kCustomWidgets); ++i) {
    custom_widgets[i] = *address + offset;
    for (const char character : kCustomWidgets[i]) {
      (*storage)[offset++] = static_cast<std::byte>(character);
    }
    ++offset;
  }
  return rex::Ok();
}

// The options page is also constructed from the pause menu. Compact both
// native columns equally so the last selector stays inside the parchment.
REX_HOOK_RAW(sub_8218F790) {
  building_options = text_addresses[0].label != 0;
  const rex::ScopeGuard finish([] { building_options = false; });
  __imp__sub_8218F790(ctx, base);
}

REX_MIDASM_HOOK(CompactHp5OptionsRows, (PPCRegister& row)) {
  if (building_options) {
    row.f64 *= 0.315;
  }
}
REX_MIDASM_AT(CompactHp5OptionsRows, 0x822ADF94, before, f0);
REX_MIDASM_AT(CompactHp5OptionsRows, 0x822AE4E8, before, f0);

REX_HOOK_RAW(sub_822ABB78) {
  if (building_options && ctx.lr == 0x8218F824) {
    const PPCContext input = ctx;
    const auto fpscr = ctx.fpscr.GetCSR();
    const u32 menu = ctx.r3.u32;
    const bool difficulty = REX_LOAD_U8(menu + 36856) == 0;
    const bool autosave = REX_LOAD_U32(menu + 6 * kWidgetStride + 800) != 0;
    const u32 first_row = 2 + difficulty + autosave;
    options_menu = menu;
    aa_caps = NativeCaps();
    for (u32 i = 0; i < std::size(kRows); ++i) {
      const u32 slot = kRows[i].slot;
      const auto index = ReadChoice(i);
      REX_STORE_U32(menu + kChoiceIndexOffset + slot * kOptionStride, index);
      REX_STORE_U32(menu + kSavedChoiceIndexOffset + slot * kOptionStride, index);
      REX_STORE_U32(menu + kChoiceCountOffset + slot * kOptionStride, ChoiceCount(i));
      active_row = i;
      ctx.r3 = input.r3;
      ctx.r4 = input.r4;
      ctx.r5.u64 = first_row + i;
      sub_822AF550(ctx, base);
    }
    active_row = std::size(kRows);
    ctx = input;
    ctx.fpscr.SetCSR(fpscr);
  }
  __imp__sub_822ABB78(ctx, base);
}

REX_HOOK_RAW(sub_822ADE00) {
  if (active_row < std::size(kRows) && ctx.lr == 0x822AF600) {
    const auto& row = kRows[active_row];
    ctx.r6.u64 = row.slot;
    const auto* custom = std::ranges::find(kCustomSlots, row.slot);
    const u32 name = row.widget_name ? row.widget_name : custom_widgets[custom - std::begin(kCustomSlots)];
    REX_STORE_U32(ctx.r5.u32 + 64, name);
    SetDescriptorText(base, ctx.r5.u32, text_addresses[active_row].label);
  }
  __imp__sub_822ADE00(ctx, base);
}

REX_HOOK_RAW(sub_822AE0F8) {
  if (active_row < std::size(kRows) && ctx.lr == 0x822AF644) {
    const u32 slot = kRows[active_row].slot;
    const auto index = REX_LOAD_U32(ctx.r3.u32 + kChoiceIndexOffset + slot * kOptionStride);
    ctx.r6.u64 = slot;
    SetDescriptorText(base, ctx.r5.u32, text_addresses[active_row].choices[ChoiceSlot(active_row, index)]);
  }
  __imp__sub_822AE0F8(ctx, base);
}

REX_HOOK_RAW(sub_822ACF38) {
  const u32 menu = ctx.r3.u32;
  const u32 widget = ctx.r4.u32;
  const auto caller = ctx.lr;
  const bool options = menu == options_menu && IsOptionsPage(base);
  __imp__sub_822ACF38(ctx, base);
  if (!options) {
    return;
  }
  if (widget && ctx.r3.u32 == kUnmappedSlot) {
    const u32 name = REX_LOAD_U32(widget + 96);
    if (name) {
      const std::string_view widget_name = reinterpret_cast<const char*>(base + name);
      for (u32 i = 0; i < std::size(kCustomWidgets); ++i) {
        if (widget_name == kCustomWidgets[i]) {
          ctx.r3.u64 = kCustomSlots[i];
          break;
        }
      }
    }
  }
  if (caller == 0x822ADB8C && ((ctx.r3.u32 >= 8 && ctx.r3.u32 <= 14) || (ctx.r3.u32 >= 18 && ctx.r3.u32 <= 20))) {
    // The original activation handlers are unrelated. Apply on Continue.
    ctx.r3.u64 = kUnmappedSlot;
  }
}

REX_HOOK_RAW(sub_822AD3C0) {
  const u32 slot = ctx.r5.u32;
  const u32 row = FindRow(slot);
  if (row == std::size(kRows) ||
      ctx.r3.u32 != options_menu || (!building_options && !IsOptionsPage(base))) {
    __imp__sub_822AD3C0(ctx, base);
    return;
  }
  const u32 menu = ctx.r3.u32;
  const u32 index_address = menu + kChoiceIndexOffset + slot * kOptionStride;
  const auto index = REX_LOAD_U32(index_address);
  UpdateValueText(base, menu, row, index < ChoiceCount(row) ? index : 0);
}

// The original confirmation submits the current indices on Yes and uses the
// saved indices on No. Partial game-only updates do not commit graphics.
REX_HOOK_RAW(sub_822AD260) {
  const u32 menu = ctx.r3.u32;
  const bool apply = menu == options_menu && ctx.r5.s32 == -1 && IsOptionsPage(base);
  if (apply) {
    const bool accept = ctx.r4.u32 == 1;
    bool changed = false;
    for (u32 row = 0; row < std::size(kRows); ++row) {
      const u32 slot = kRows[row].slot;
      const u32 index_address = menu + kChoiceIndexOffset + slot * kOptionStride;
      const u32 saved_address = menu + kSavedChoiceIndexOffset + slot * kOptionStride;
      const auto saved = REX_LOAD_U32(saved_address);
      const auto index = REX_LOAD_U32(index_address);
      if (index == saved) {
        continue;
      }
      if (accept && index < ChoiceCount(row)) {
        if (auto result = SetChoice(row, index); result) {
          REX_STORE_U32(saved_address, index);
          if (kRows[row].setting == "hid.vibration") hp5::VibrationChanged(index != 0);
          changed = true;
          continue;
        } else {
          REXLOG_WARN("HP5: could not set {}: {}", kRows[row].setting, result.error().message);
        }
      }
      REX_STORE_U32(index_address, saved);
      UpdateValueText(base, menu, row, saved);
    }
    if (changed) {
      ApplyWorldSettings();
      if (auto result = REX_SETTINGS().Save(REX_PATHS().config_file.Get()); !result) {
        REXLOG_WARN("HP5: could not save graphics options: {}", result.error().message);
      }
    }
  }
  __imp__sub_822AD260(ctx, base);
  // The original options handler also writes its hidden rumble preference.
  if (apply) REX_STORE_U8(0x8274B6E4, SettingText("hid.vibration") == "true" ? 1 : 0);
}

// BloomRender's world pass returns zero for an inactive effect.
REX_HOOK_RAW(sub_82383E48) {
  if (!bloom_enabled.load(std::memory_order_relaxed)) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_82383E48(ctx, base);
}

// The Lion post chain has two additional full-screen glow passes.
// Both natively return early when their individual disable flags are set.
REX_HOOK_RAW(sub_823ABD10) {
  if (bloom_enabled.load(std::memory_order_relaxed)) __imp__sub_823ABD10(ctx, base);
}
REX_HOOK_RAW(sub_823ADA78) {
  if (bloom_enabled.load(std::memory_order_relaxed)) __imp__sub_823ADA78(ctx, base);
}

// The stock shadow target borrows bgloommipmap0, which MUST stay 256x256
// in the post chain. Give the shadow pass its own name in the target cache.
REX_HOOK_RAW(sub_823F1008) {
  if (ctx.lr == 0x82394D24 && ctx.r6.u32 == 256 && ctx.r7.u32 == 256) {
    ctx.r3.u64 = 0x820CD21C; // DynamicShadow
    ctx.r6.u64 = ctx.r7.u64 = 320;
  }
  __imp__sub_823F1008(ctx, base);
}

// PluginGameCamera stores NearClipDistance at +48 and BaseFarClipDistance
// at +52. Both entry points copy a fresh value, never compound a prior edit.
static void ExtendWorldCamera(u8* base, u32 camera) {
  const float far_plane = std::bit_cast<float>(REX_LOAD_U32(camera + 52));
  if (far_plane >= 25.f && far_plane <= 5000.f) {
    REX_STORE_U32(camera + 52, std::bit_cast<u32>(far_plane * 1.10f));
  }
}
REX_HOOK_RAW(sub_82299668) {
  const u32 camera = ctx.r3.u32;
  __imp__sub_82299668(ctx, base);
  ExtendWorldCamera(base, camera);
}
REX_HOOK_RAW(sub_822999C8) {
  const u32 camera = ctx.r3.u32;
  const bool far_changed = ctx.r5.u32 == 10;
  __imp__sub_822999C8(ctx, base);
  if (far_changed) ExtendWorldCamera(base, camera);
}

// The courtyard gate and the exterior castle shell share a visible edge,
// but the shell only belongs to the sector beyond the arch. A small turn
// can hide that sector while a strip of wall is still visible. Include
// the courtyard in this instance's cached sector membership. Its individual
// meshes still go through the game's normal frustum and distance tests.
REX_HOOK_RAW(sub_823B0348) {
  const u32 instance = ctx.r3.u32;
  const bool world_pass = ctx.lr == 0x823B1960;
  __imp__sub_823B0348(ctx, base);
  constexpr u64 exterior = u64{1} << 28;
  constexpr u64 courtyard = u64{1} << 25;
  if (!world_pass || REX_LOAD_U64(instance + 592) != exterior ||
      REX_LOAD_U64(instance + 600) != 0) return;

  // Sector numbers are local to a level. Match the shell's model-space
  // bounds too, so a different level using the same bit stays untouched.
  const float x_min = std::bit_cast<float>(u32(REX_LOAD_U32(instance + 160)));
  const float x_max = std::bit_cast<float>(u32(REX_LOAD_U32(instance + 176)));
  if (x_min > -49.51f && x_min < -49.49f && x_max > 562.66f && x_max < 562.69f) {
    REX_STORE_U64(instance + 592, exterior | courtyard);
  }
}

// Projected shadows can cross the screen edge while their caster is
// outside it. Only pad the first visibility test. The later mesh and
// receiver passes still use the exact bounds and the real camera.
template <typename Test>
static void TestShadowCaster(PPCContext& ctx, u8* base, Test test) {
  const u32 box = ctx.r3.u32;
  auto read = [&](u32 offset) {
    return std::bit_cast<float>(u32(REX_LOAD_U32(box + offset)));
  };
  const float height = read(20) - read(4);
  if (!(height > 0.f && height < 50.f && read(0) <= read(16) && read(8) <= read(24))) {
    test(ctx, base);
    return;
  }
  const float reach = std::clamp(2.f * height, 0.5f, 3.f);
  const u64 sp = ctx.r1.u64;
  ctx.r1.u64 -= rex::ppc::kRedZone + 48;
  const u32 padded = ctx.r1.u32 + 16;
  for (u32 i = 0; i < 3; ++i) {
    const float margin = i == 1 ? 0.25f * reach : reach;
    REX_STORE_U32(padded + i * 4, std::bit_cast<u32>(read(i * 4) - margin));
    REX_STORE_U32(padded + 16 + i * 4, std::bit_cast<u32>(read(16 + i * 4) + margin));
  }
  REX_STORE_U32(padded + 12, u32(REX_LOAD_U32(box + 12)));
  REX_STORE_U32(padded + 28, u32(REX_LOAD_U32(box + 28)));
  ctx.r3.u64 = padded;
  test(ctx, base);
  ctx.r1.u64 = sp;
}

REX_HOOK_RAW(sub_823F7190) {
  if (ctx.lr == 0x823B1DDC && REX_LOAD_U32(ctx.r3.u32 + 152) == 3) {
    TestShadowCaster(ctx, base, __imp__sub_823F7190);
    return;
  }
  __imp__sub_823F7190(ctx, base);
}

REX_HOOK_RAW(sub_823F7240) {
  // The skinned actor pass tests actor+736 before it builds the shadow
  // list. Its shadow type is at +452. Skip all subsequent mesh tests.
  const u32 actor = ctx.r31.u32;
  if (ctx.lr == 0x823B644C && ctx.r3.u32 == actor + 736 &&
      REX_LOAD_U32(actor + 452) == 3) {
    TestShadowCaster(ctx, base, __imp__sub_823F7240);
    return;
  }
  __imp__sub_823F7240(ctx, base);
}

// The stock frontend allocates only 4 KiB for widget child lists. The
// expanded page needs more list headers and nodes even for hidden rows.
REX_HOOK_RAW(sub_82356980) {
  if (ctx.lr == 0x8221C690 && ctx.r4.u32 == 4096) ctx.r4.u64 = 12288;
  __imp__sub_82356980(ctx, base);
}
