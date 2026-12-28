#include <array>
#include <filesystem>

#include <imgui.h>
#include <rex/app/title_app.h>
#include <rex/gpu/graphics_system.h>
#include <rex/platform/file.h>
#include <rex/string/text.h>
#include <rex/ui/ui_system.h>
#include <rex/xenos/fetch.h>

#include "generated/default/hp5_init.h"
#include "hp5_debug.h"
#include "hp5_framerate.h"
#include "hp5_input.h"
#include "hp5_options.h"
#include "hp5_pause.h"
#include "hp5_recomp.h"
#include "menus.h"
#include "version.h"
#include "hp5_text.h"
#include "hp5_ui_text.h"

namespace {

class Hp5Settings final : public rex::SettingOwner {
 public:
  Hp5Settings() : SettingOwner("hp5") {}
  REX_SETTING(bool, bloom, true, "Enable bloom");
  REX_SETTING(bool, depth_of_field, false, "Depth of field during character conversations");
  REX_SETTING(bool, color_grading, false, "Cinematic color grading");
  REX_SETTING(bool, gtao, false, "Ground-truth ambient occlusion");
  REX_SETTING(std::string, window_mode, "", "Window display mode",
              rex::Allowed("", "windowed", "fullscreen"));
  REX_SETTING(std::string, text_language, "", "Game text language", rex::Allowed("", "en", "ru", "de", "fr", "es", "it"));
  REX_SETTING(std::string, voice_language, "", "Game voice language", rex::Allowed("", "en", "ru"));
  REX_SETTING(std::string, language, hp5::text::SystemLanguage(), "Legacy game language",
              rex::Allowed("en", "ru"));
};

std::filesystem::path FindProjectRoot(std::filesystem::path directory) {
  for (auto parent = directory; !parent.empty(); parent = parent.parent_path()) {
    std::error_code error;
    if (std::filesystem::is_regular_file(parent / "assets" / "default.xex", error)) {
      return parent;
    }
    if (parent == parent.parent_path()) {
      break;
    }
  }
  return {};
}

}  // namespace

class Hp5App : public rex::app::TitleApp {
 public:
  Hp5App() : TitleApp("hp5", kPPCImageConfig) {}

 protected:
  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    REX_TRY_VOID(TitleApp::OnConfigure(settings));
    REX_TRY_VOID(settings.Register(preferences_));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "ui.title", HP5_WINDOW_TITLE));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kRuntime, "hid.mnk_mode", "false"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kRuntime, "hid.mnk_mouse", "false"));
    const auto executable_folder = rex::platform::GetExecutableFolder();
    const auto project_root = FindProjectRoot(executable_folder);
    if (project_root.empty()) {
      return rex::Ok();
    }
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "title.game_root",
                                  rex::string::PathToUTF8(project_root / "assets")));
#ifdef HP5_PORTABLE
    const auto data_root = project_root.parent_path();
#else
    const auto& data_root = project_root;
#endif
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "app.root", rex::string::PathToUTF8(data_root)));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "app.user_root", "{app.root}/saves"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "app.cache_root", "{app.root}/cache"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "app.config_file",
                                  "{app.root}/settings/hp5.toml"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "ui.video_mode_width", "1280"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "ui.video_mode_height", "720"));
    return rex::Ok();
  }

  rex::AppSysRequirements GetRequirements() const override {
    const auto requirements = TitleApp::GetRequirements();
    const auto mode = preferences_.window_mode.Get();
    auto& settings = REX_SETTINGS();
    const auto set_initial = [&](std::string_view name, std::string_view value) {
      const auto setting = settings.Find(name);
      if (setting && (*setting)->GetLayer() >= rex::SettingLayer::kEnvironment) {
        return;
      }
      const auto result = settings.SetText(rex::SettingLayer::kRuntime, name, value);
      if (!result) {
        REXLOG_WARN("HP5: could not apply {}: {}", name, result.error().message);
      }
    };
    if (!mode.empty()) {
      set_initial("ui.fullscreen", mode == "fullscreen" ? "true" : "false");
    } else if (hp5::recomp::Environment("RECOMPLAUNCHER_MODE", "bigpicture")) {
      set_initial("ui.fullscreen", "true");
    } else if (hp5::recomp::Environment("RECOMPLAUNCHER_MODE", "desktop")) {
      set_initial("ui.fullscreen", "false");
    }
#ifndef HP5_PORTABLE
    const auto text = preferences_.text_language.Get().empty()
                          ? preferences_.language.Get() : preferences_.text_language.Get();
    const auto voice = preferences_.voice_language.Get().empty()
                           ? preferences_.language.Get() : preferences_.voice_language.Get();
    if (text != "en" || voice == "ru") {
      const auto root = FindProjectRoot(rex::platform::GetExecutableFolder());
      auto localized = root / "assets" /
                       (text == voice ? "ru" : "text-" + text + "-voice-" + voice);
#if REX_PLATFORM_WIN32
      if (!root.empty() && hp5::text::Index(text) >= 0) {
        try {
          localized = hp5::text::Prepare(root, text, voice);
          hp5::text::active = hp5::text::Index(text);
        } catch (const std::exception& e) {
          REXLOG_WARN("HP5: could not prepare {} text: {}", text, e.what());
          localized = voice == "ru" ? root / "assets" / "text-en-voice-ru" : root / "assets";
          MessageBoxW(nullptr, L"Cannot prepare the selected language. Check the game files and "
                       L"free disk space (3 GB). Using English text for this session.",
                       L"HP5 Recompiled", MB_OK | MB_ICONWARNING);
        }
      }
#endif
      std::error_code error;
      if (!root.empty() && std::filesystem::is_regular_file(localized / "default.xex", error)) {
        // This path is derived from the language and must stay out of hp5.toml.
        const auto result = settings.SetText(rex::SettingLayer::kTitle, "title.game_root",
                                             rex::string::PathToUTF8(localized));
        if (!result) {
          hp5::text::active = -1;
          REXLOG_WARN("HP5: could not select localized game data: {}", result.error().message);
        }
      } else {
        REXLOG_WARN("HP5: localized game data could not be found");
      }
    }
#endif
    return requirements;
  }

  rex::Result<void> OnInit() override {
    REX_TRY_VOID(TitleApp::OnInit());
    const auto root = FindProjectRoot(rex::platform::GetExecutableFolder());
    const auto game_root = REX_SETTINGS().Find("title.game_root");
    if (!root.empty() && game_root) {
      const auto directory = rex::string::to_path((*game_root)->GetText()).lexically_normal();
      russian_ = directory == root / "assets" / "ru" ||
                 directory == root / "assets" / "text-ru-voice-en";
    }
    const auto debug_menu = russian_ ? +[](rex::ui::IUISystem&) { return hp5::MakeDebugMenu(true); }
                                     : +[](rex::ui::IUISystem&) { return hp5::MakeDebugMenu(false); };
    const std::array overlays{
        rex::ui::OverlayConfig{"hp5_debug", {rex::VirtualKey::kH, rex::KeyModifiers::kCtrl}, debug_menu},
    };
    REX_TRY_VOID(GetUI().AddOverlays(overlays));
#if REX_PLATFORM_WIN32
    std::array<wchar_t, MAX_PATH> windows{};
    const auto length = GetWindowsDirectoryW(windows.data(), windows.size());
    if (length && length < windows.size()) {
      const auto fonts_dir = std::filesystem::path(windows.data()) / "Fonts";
      (void)GetUI().RunSynchronous([this, fonts_dir] {
        auto& fonts = GetUI().GetFonts();
        const auto load_font = [&](const wchar_t* filename, float size) -> ImFont* {
          const auto path = fonts_dir / filename;
          std::error_code error;
          if (!std::filesystem::is_regular_file(path, error)) return nullptr;
          return fonts.AddFontFromFileTTF(rex::string::PathToUTF8(path).c_str(), size, nullptr,
                                          fonts.GetGlyphRangesCyrillic());
        };
        if (russian_) {
          if (auto* russian_font = load_font(L"arial.ttf", 16.0f)) {
            GetUI().GetImGuiIO().FontDefault = russian_font;
          }
        }
        hp5::SetAchievementFont(load_font(L"georgia.ttf", 18.0f));
      });
    }
    if (auto window = GetUI().GetNativeWindow(); window && window->type == rex::NativeWindow::Type::kWin32) {
      const auto instance = GetModuleHandleW(nullptr);
      const auto handle = static_cast<HWND>(window->window);
      const auto resource = MAKEINTRESOURCEW(HP5_ICON_RESOURCE);
      const auto apply_icon = [&](WPARAM size, int width_metric, int height_metric) {
        if (auto icon = LoadImageW(instance, resource, IMAGE_ICON, GetSystemMetrics(width_metric),
                                   GetSystemMetrics(height_metric), LR_SHARED)) {
          SendMessageW(handle, WM_SETICON, size, reinterpret_cast<LPARAM>(icon));
        }
      };
      apply_icon(ICON_SMALL, SM_CXSMICON, SM_CYSMICON);
      apply_icon(ICON_BIG, SM_CXICON, SM_CYICON);
    }
#endif
    return rex::Ok();
  }

  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    hp5::ResetChapterJump();
    hp5::PrepareInput(GetInput(), GetUI());
    auto& graphics = GetGraphics().GetSettings();
    REX_TRY_VOID(graphics.anisotropic_override.Set(
        rex::SettingLayer::kRuntime, static_cast<i32>(rex::xenos::AnisoFilter::kMax161)));
    hp5::SetFramerateSettings(graphics);
    REX_TRY_VOID(hp5::PrepareOptions(title, GetUI().GetVideoMode(), russian_,
                                     GetGraphics().GetDriverName() == "d3d12"));
    REX_TRY_VOID(hp5::PreparePauseMenu(title, GetUI(), russian_));
    hp5::recomp::Start(title.GetAchievementManager());
    return TitleApp::OnTitleLaunch(title);
  }

  void OnTitleExit(rex::kernel::TitleExitReason reason) override {
    hp5::recomp::Stop();
    TitleApp::OnTitleExit(reason);
  }

  void OnStop() override {
    hp5::recomp::Stop();
    TitleApp::OnStop();
  }

 private:
  Hp5Settings preferences_;
  bool russian_ = false;
};

REX_TITLE_APP(Hp5App)
