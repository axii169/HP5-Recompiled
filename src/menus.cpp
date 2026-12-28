#include "hp5_ui_text.h"
#include "menus.h"
#include "hp5_debug.h"
#include "hp5_recomp.h"
#include "hp5_input.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <imgui_internal.h>
#include <rex/filesystem/xdbf.h>
#include <rex/logging/log_category.h>
#include "ui/overlay/image_decode.h"
#include <rex/ui/ui_system.h>
#include <rex/xam/achievement_manager.h>
#include <rex/xam/input.h>

namespace hp5 {
namespace {

const char* Translate(bool russian, const char* english, const char* translated) {
  return russian ? translated : hp5::text::Overlay(english);
}

class MenuStyle {
 public:
  MenuStyle() {
    ImGui::PushFont(nullptr, 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 12));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 5));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 8));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.09f, 0.09f, 0.10f, 0.97f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.10f, 0.10f, 0.11f, 0.99f));
    ImGui::PushStyleColor(ImGuiCol_TitleBg, ImVec4(0.17f, 0.15f, 0.13f, 1));
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, ImVec4(0.25f, 0.21f, 0.15f, 1));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.47f, 0.39f, 0.28f, 1));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.19f, 0.18f, 0.17f, 1));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.31f, 0.25f, 0.18f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.44f, 0.35f, 0.24f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.51f, 0.40f, 0.27f, 1));
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.31f, 0.25f, 0.18f, 1));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.44f, 0.35f, 0.24f, 1));
    ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(0.84f, 0.70f, 0.49f, 1));
  }
  ~MenuStyle() {
    ImGui::PopStyleColor(12);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
  }
};

class DebugMenu final : public rex::ui::DialogBase {
 public:
  explicit DebugMenu(bool russian) : russian_(russian) {}
  bool WantsExclusiveInput() const override { return true; }
  void OnShow() override {
    hp5::recomp::DebugTools();
    confirm_jump_ = false;
    achievement_id_ = 0;
    achievement_status_ = nullptr;
    catalog_.clear();
  }

  bool Draw(ImGuiIO&) override {
    const MenuStyle menu_style;
    bool open = true;
    if (ImGui::Begin(Translate(russian_, "Debug Menu", "Меню отладки"), &open,
                     ImGuiWindowFlags_AlwaysAutoResize)) {
      DrawChapters();
      ImGui::Separator();
      if (ImGui::CollapsingHeader(Translate(russian_, "Achievement testing", "Тест достижений"))) {
        DrawAchievementTesting();
      }
    }
    ImGui::End();
    return open;
  }

 private:
  unsigned chapter_ = 3;
  void DrawChapters() {
    const auto tr = [this](const char* en, const char* ru) { return Translate(russian_, en, ru); };
    const char* chapters[] = {
        tr("Little Whinging", "Литтл-Уингинг"), tr("Grimmauld Place", "Площадь Гриммо"),
        tr("Hogwarts", "Хогвартс"), tr("Room of Requirement", "Выручай-комната"),
        tr("Occlumency", "Окклюменция"), tr("Christmas at Grimmauld Place", "Рождество на площади Гриммо"),
        tr("Dumbledore's last days", "Последние дни Дамблдора"),
        tr("Umbridge's Hogwarts", "Хогвартс при Амбридж"),
        tr("Hall of Prophecy", "Зал пророчеств"), tr("Ministry atrium", "Атриум Министерства"),
        tr("Free roam", "Свободная игра")};
    static_assert(std::size(chapters) == kStoryChapters);
    const auto current = CurrentChapter();
    const bool ready = GetChapterJump() == ChapterJump::Ready;
    if (!ready) confirm_jump_ = false;
    ImGui::TextUnformatted(tr("Story chapter", "Сюжетная глава"));
    if (current && current <= kStoryChapters) {
      ImGui::TextDisabled("%s  %02u  %s", tr("Current", "Сейчас"), current, chapters[current-1]);
    }
    if (ChapterBackupFailed()) {
      ImGui::TextUnformatted(tr("Backup failed. Jump cancelled.", "Не удалось создать копию. Переход отменён."));
    }
    ImGui::BeginDisabled(!ready || confirm_jump_);
    ImGui::SetNextItemWidth(315);
    if (ImGui::BeginCombo("##chapter", chapters[chapter_-1])) {
      for (unsigned i = 1; i <= kStoryChapters; ++i) {
        const auto name = std::format("{:02}  {}", i, chapters[i-1]);
        if (ImGui::Selectable(name.c_str(), i == chapter_)) chapter_ = i;
        if (i == chapter_) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (confirm_jump_) {
      if (chapter_ < current) {
        ImGui::TextUnformatted(tr("Later story objectives will be reset.",
                                  "Последующие сюжетные задания будут сброшены."));
      }
      ImGui::TextUnformatted(tr("Finish any dialogue or scripted event first.",
                                "Дождитесь конца диалога или сюжетной сцены."));
      ImGui::TextUnformatted(tr("Jump to chapter? Autosaves and achievements may change.",
                                "Переход может изменить автосохранение и достижения."));
      ImGui::TextDisabled("%s", tr("Progress will be copied to saves/_backups first.",
                                    "Сначала сохраним копию в saves/_backups."));
      if (ImGui::Button(tr("Confirm jump", "Перейти"))) {
        RequestChapter(chapter_);
        confirm_jump_ = false;
      }
      ImGui::SameLine();
      if (ImGui::Button(tr("Cancel", "Отмена"))) confirm_jump_ = false;
    } else {
      ImGui::BeginDisabled(!ready || chapter_ == current);
      if (ImGui::Button(tr("Go to chapter", "Перейти к главе"))) confirm_jump_ = true;
      ImGui::EndDisabled();
      if (!ready) ImGui::TextDisabled("%s", tr("Available in a loaded game.", "Доступно после загрузки игры."));
    }
  }

  void DrawAchievementTesting() {
    const auto tr = [this](const char* en, const char* ru) { return Translate(russian_, en, ru); };
    auto* manager = GetDebugAchievementManager();
    if (!manager) {
      catalog_.clear();
      achievement_id_ = 0;
      achievement_status_ = nullptr;
      ImGui::TextDisabled("%s", tr("Available after the game has started.",
                                   "Доступно после запуска игры."));
      return;
    }

    if (catalog_.empty()) {
      catalog_ = manager->ListAchievements();
      if (catalog_.empty()) {
        ImGui::TextDisabled("%s", tr("The achievement catalog is unavailable.",
                                     "Список достижений недоступен."));
        return;
      }
      achievement_id_ = catalog_.front().id;
    }

    auto selected = std::ranges::find(catalog_, achievement_id_, &rex::Achievement::id);
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetIO().DisplaySize.x * 0.42f, 220.0f, 480.0f));
    if (ImGui::BeginCombo("##AchievementToTest", selected->label.c_str(),
                          ImGuiComboFlags_HeightLarge)) {
      for (const auto& achievement : catalog_) {
        const bool current = achievement.id == achievement_id_;
        ImGui::PushID(static_cast<int>(achievement.id));
        if (ImGui::Selectable(achievement.label.c_str(), current)) {
          achievement_id_ = achievement.id;
          achievement_status_ = nullptr;
        }
        if (current) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
      selected = std::ranges::find(catalog_, achievement_id_, &rex::Achievement::id);
    }

    const bool unlocked = manager->IsUnlocked(achievement_id_);
    ImGui::TextUnformatted(unlocked ? tr("Unlocked", "Получено") : tr("Locked", "Не получено"));
    ImGui::BeginDisabled(unlocked);
    if (ImGui::Button(tr("Unlock and notify", "Выдать и показать уведомление"))) {
      using rex::xam::AchievementNotification;
      using rex::xam::AchievementUnlockResult;
      recomp::testing_unlock = true;
      const auto result = manager->UnlockAchievement(achievement_id_, AchievementNotification::kShow);
      recomp::testing_unlock = false;
      switch (result) {
        case AchievementUnlockResult::kUnlocked:
          achievement_status_ = tr("Achievement unlocked.", "Достижение получено.");
          break;
        case AchievementUnlockResult::kAlreadyUnlocked:
          achievement_status_ = tr("Already unlocked.", "Достижение уже получено.");
          break;
        case AchievementUnlockResult::kUnknownAchievement:
          achievement_status_ = tr("Achievement unavailable.", "Достижение недоступно.");
          break;
      }
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!unlocked);
    const char* reset_title = tr("Reset achievement", "Сбросить достижение");
    if (ImGui::Button(reset_title)) {
      ImGui::OpenPopup(reset_title);
    }
    ImGui::EndDisabled();
    if (ImGui::BeginPopupModal(reset_title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::TextUnformatted(selected->label.c_str());
      ImGui::TextUnformatted(tr("Remove this unlock from your local profile?",
                                "Убрать это достижение из локального профиля?"));
      if (ImGui::Button(tr("Cancel", "Отмена"))) {
        ImGui::CloseCurrentPopup();
      }
      ImGui::SetItemDefaultFocus();
      ImGui::SameLine();
      if (ImGui::Button(tr("Reset", "Сбросить"))) {
        const auto result = manager->ResetAchievement(achievement_id_);
        if (result) {
          achievement_status_ = tr("Achievement reset.", "Достижение сброшено.");
        } else {
          REXLOG_WARN("HP5: could not reset achievement {}: {}", achievement_id_,
                       result.error().message);
          achievement_status_ = tr("Could not save the reset.", "Не удалось сохранить сброс.");
        }
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    }
    if (achievement_status_) ImGui::TextDisabled("%s", achievement_status_);
  }

  bool confirm_jump_ = false;
  bool russian_;
  std::vector<rex::Achievement> catalog_;
  u32 achievement_id_ = 0;
  const char* achievement_status_ = nullptr;
};

ImFont* achievement_font;

std::atomic<bool> achievement_dialog_open;
std::atomic<bool> achievement_dialog_back;
std::atomic<int> achievement_scroll_steps;
std::atomic<int> achievement_tab_steps;

enum class AchievementTab { All, Unlocked, Locked, Count };
constexpr int kTabCount = static_cast<int>(AchievementTab::Count);
const ImVec4 kGold{0.91f, 0.76f, 0.48f, 1};
const ImVec4 kMuted{0.70f, 0.68f, 0.63f, 1};

class AchievementsMenu final : public rex::ui::DialogBase {
 public:
  AchievementsMenu(std::vector<rex::Achievement> achievements,
                   std::unique_ptr<rex::filesystem::IXDBFTitleData> database, bool russian)
      : achievements_(std::move(achievements)),
        unlocked_(std::ranges::count(achievements_, true, &rex::Achievement::unlocked)),
        database_(std::move(database)),
        russian_(russian) {}

  ~AchievementsMenu() override {
    if (ImGui::GetCurrentContext()) {
      for (const auto& icon : icons_) {
        if (icon) ImGui::UnregisterUserTexture(icon.get());
      }
    }
    achievement_dialog_open.store(false);
  }

  bool Draw(ImGuiIO& io) override {
    if (achievement_dialog_back.exchange(false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
      closing_ = true;
      for (const auto& icon : icons_) {
        if (icon && icon->Status != ImTextureStatus_Destroyed) {
          // Keep the request permanent so the renderer does not recreate the icon.
          icon->WantDestroyNextFrame = true;
          icon->SetStatus(ImTextureStatus_WantDestroy);
        }
      }
    }
    if (closing_ && std::ranges::all_of(icons_, [](const auto& icon) {
          return !icon || icon->Status == ImTextureStatus_Destroyed;
        })) {
      return false;
    }
    if (icons_.empty() && !closing_) LoadIcons();

    const MenuStyle style;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.061f, 0.069f, 0.08f, 0.97f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.085f, 0.091f, 0.10f, 1));
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, kGold);
    ImGui::PushStyleColor(ImGuiCol_Separator, ImVec4(0.48f, 0.39f, 0.26f, 0.7f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0.12f, 0.11f, 0.10f, 1));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImVec4(0.52f, 0.42f, 0.30f, 1));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4(0.65f, 0.52f, 0.36f, 1));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, ImVec4(0.76f, 0.60f, 0.41f, 1));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.19f, 0.17f, 0.14f, 1));
    const auto display = io.DisplaySize;
    const float scale = std::clamp(display.y / 760.0f, 0.65f, 2.0f);
    ImGui::SetNextWindowPos({display.x * 0.5f, display.y * 0.5f}, ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::min(display.x * 0.94f, 1120 * scale), display.y * 0.9f});
    constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                           ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("##HP5Achievements", nullptr, flags) && !closing_) {
      ImGui::PushFont(achievement_font, 18 * scale);
      DrawContents(scale);
      ImGui::PopFont();
    }
    ImGui::End();
    ImGui::PopStyleColor(9);
    return true;
  }

 private:
  void LoadIcons() {
    icons_.resize(achievements_.size());
    if (!database_) return;
    for (size_t i = 0; i < achievements_.size(); ++i) {
      const auto image = database_->GetEntry(rex::filesystem::XDBFSection::kImage,
                                             achievements_[i].image_id);
      if (!image) continue;
      int width = 0;
      int height = 0;
      const auto pixels = rex::ui::DecodeImageRGBA(image.buffer, image.size, width, height);
      if (pixels.empty()) continue;
      auto texture = std::make_unique<ImTextureData>();
      texture->Create(ImTextureFormat_RGBA32, width, height);
      std::memcpy(texture->GetPixels(), pixels.data(), pixels.size());
      texture->UseColors = true;
      ImGui::RegisterUserTexture(texture.get());
      icons_[i] = std::move(texture);
    }
    database_.reset();
  }

  void DrawIcon(size_t index, ImVec2 at, float size) const {
    const ImVec2 end{at.x + size, at.y + size};
    auto* draw = ImGui::GetWindowDrawList();
    if (const auto& texture = icons_[index]) {
      const auto tint = achievements_[index].unlocked ? IM_COL32_WHITE : IM_COL32(155, 155, 155, 255);
      draw->AddImage(texture->GetTexRef(), at, end, {0, 0}, {1, 1}, tint);
    } else {
      draw->AddRectFilled(at, end, IM_COL32(50, 43, 34, 255));
    }
    draw->AddRect(at, end, IM_COL32(150, 122, 74, 255));
  }

  void DrawContents(float scale) {
    const auto tr = [this](const char* en, const char* ru) { return Translate(russian_, en, ru); };
    const auto content_left = ImGui::GetCursorPosX();
    const float width = ImGui::GetContentRegionAvail().x;
    const auto counter = russian_ ? std::format("Открыто {} из {}", unlocked_, achievements_.size())
                                  : std::format("{}  {} / {}", tr("Unlocked", "Полученные"), unlocked_, achievements_.size());
    ImGui::PushFont(achievement_font, 33 * scale);
    ImGui::TextUnformatted(tr("Achievements", "Достижения"));
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::SetCursorPosX(content_left + width - ImGui::CalcTextSize(counter.c_str()).x);
    ImGui::TextColored(kGold, "%s", counter.c_str());
    ImGui::ProgressBar(achievements_.empty() ? 0.0f : static_cast<float>(unlocked_) / achievements_.size(),
                       {width, 5 * scale}, "");

    const auto old_tab = tab_;
    const int change = achievement_tab_steps.exchange(0);
    tab_ = static_cast<AchievementTab>((static_cast<int>(tab_) + change % kTabCount + kTabCount) %
                                       kTabCount);
    const char* names[]{tr("All", "Все"), tr("Unlocked", "Полученные"),
                        tr("Locked", "Неполученные")};
    for (int i = 0; i < kTabCount; ++i) {
      if (i) ImGui::SameLine();
      const bool current = i == static_cast<int>(tab_);
      if (current) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.47f, 0.36f, 0.21f, 1));
      if (ImGui::Button(names[i], {(width - 2 * ImGui::GetStyle().ItemSpacing.x) / kTabCount, 0})) {
        tab_ = static_cast<AchievementTab>(i);
      }
      if (current) ImGui::PopStyleColor();
    }

    std::vector<size_t> visible;
    for (size_t i = 0; i < achievements_.size(); ++i) {
      if (tab_ == AchievementTab::All ||
          achievements_[i].unlocked == (tab_ == AchievementTab::Unlocked)) {
        visible.push_back(i);
      }
    }
    if (old_tab != tab_) selected_ = 0;
    const int steps = achievement_scroll_steps.exchange(0);
    const int old_selection = selected_;
    selected_ = std::clamp(selected_ + steps, 0, std::max(0, static_cast<int>(visible.size()) - 1));

    const float footer = ImGui::GetTextLineHeightWithSpacing() * 2;
    const float height = std::max(30.0f, ImGui::GetContentRegionAvail().y - footer);
    const float list_width = (width - ImGui::GetStyle().ItemSpacing.x) * 0.56f;
    if (ImGui::BeginChild("List", {list_width, height}, ImGuiChildFlags_Borders)) {
      if (visible.empty()) {
        ImGui::TextWrapped("%s", achievements_.empty()
            ? tr("The achievement catalog is unavailable.", "Список достижений недоступен.")
            : tr("No achievements in this tab.", "В этой вкладке пока нет достижений."));
      }
      for (int row = 0; row < static_cast<int>(visible.size()); ++row) {
        const size_t index = visible[row];
        const auto& item = achievements_[index];
        const float icon_size = 48 * scale;
        const float pad = 7 * scale;
        const float status_width = 26 * scale;
        const float row_width = ImGui::GetContentRegionAvail().x;
        const float text_width = std::max(1.0f, row_width - icon_size - 3 * pad - status_width);
        const float text_height = ImGui::CalcTextSize(item.label.c_str(), nullptr, false, text_width).y;
        const float row_height = std::max(icon_size, text_height) + 2 * pad;
        const auto at = ImGui::GetCursorScreenPos();
        ImGui::PushID(static_cast<int>(item.id));
        if (ImGui::Selectable("##achievement", selected_ == row, 0, {row_width, row_height})) {
          selected_ = row;
        }
        ImGui::PopID();
        if (selected_ == row && (old_selection != selected_ || old_tab != tab_)) {
          const auto pos = ImGui::GetWindowPos();
          const auto padding = ImGui::GetStyle().WindowPadding.y;
          if (old_tab != tab_ || at.y < pos.y + padding || at.y + row_height > pos.y + height - padding) {
            ImGui::SetScrollHereY(selected_ < old_selection || old_tab != tab_ ? 0.0f : 1.0f);
          }
        }
        DrawIcon(index, {at.x + pad, at.y + (row_height - icon_size) / 2}, icon_size);
        auto* draw = ImGui::GetWindowDrawList();
        if (selected_ == row) {
          draw->AddRectFilled(at, {at.x + 3 * scale, at.y + row_height}, ImGui::GetColorU32(kGold));
        }
        const auto color = ImGui::GetColorU32(item.unlocked ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : kMuted);
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                      {at.x + icon_size + 2 * pad, at.y + (row_height - text_height) / 2},
                      color, item.label.c_str(), nullptr, text_width);
        DrawStatus(item.unlocked, {at.x + row_width - status_width + 6 * scale, at.y + row_height / 2}, scale);
      }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.155f, 0.136f, 0.108f, 1));
    if (ImGui::BeginChild("Details", {0, height}, ImGuiChildFlags_Borders) && !visible.empty()) {
      const auto index = visible[selected_];
      const auto& item = achievements_[index];
      const float icon_size = std::min(104 * scale, ImGui::GetContentRegionAvail().x);
      DrawIcon(index, ImGui::GetCursorScreenPos(), icon_size);
      ImGui::Dummy({icon_size, icon_size});
      ImGui::PushFont(achievement_font, 26 * scale);
      ImGui::TextWrapped("%s", item.label.c_str());
      ImGui::PopFont();
      ImGui::TextColored(item.unlocked ? kGold : kMuted, "%s  |  %uG",
                         item.unlocked ? tr("Unlocked", "Получено") : tr("Locked", "Не получено"),
                         item.gamerscore);
      ImGui::Separator();
      ImGui::TextWrapped("%s", item.GetDescription().c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    const char* hint = UsesMouseAndKeyboard()
        ? tr("Up / Down - select    Left / Right - tabs    Esc - back",
             "Вверх / вниз — выбор    Влево / вправо — вкладка    Esc — назад")
        : UsesPlayStation()
        ? tr("D-pad - select    L1 / R1 - tabs    Circle - back",
             "Крестовина — выбор    L1 / R1 — вкладка    Круг — назад")
        : tr("D-pad - select    LB / RB - tabs    B - back",
             "Крестовина — выбор    LB / RB — вкладка    B — назад");
    ImGui::TextDisabled("%s", hint);
  }

  static void DrawStatus(bool unlocked, ImVec2 at, float scale) {
    auto* draw = ImGui::GetWindowDrawList();
    const auto color = ImGui::GetColorU32(unlocked ? kGold : kMuted);
    if (unlocked) {
      const ImVec2 points[]{ {at.x, at.y}, {at.x + 4 * scale, at.y + 4 * scale},
                             {at.x + 12 * scale, at.y - 5 * scale} };
      draw->AddPolyline(points, 3, color, 0, 2 * scale);
    } else {
      draw->AddRect({at.x + 2 * scale, at.y - 7 * scale},
                    {at.x + 10 * scale, at.y + 3 * scale}, color, 4 * scale, 0, 1.5f * scale);
      draw->AddRectFilled({at.x, at.y - 1 * scale}, {at.x + 12 * scale, at.y + 7 * scale},
                          color, 1.5f * scale);
    }
  }

  std::vector<rex::Achievement> achievements_;
  std::ptrdiff_t unlocked_;
  std::unique_ptr<rex::filesystem::IXDBFTitleData> database_;
  std::vector<std::unique_ptr<ImTextureData>> icons_;
  bool russian_;
  bool closing_ = false;
  AchievementTab tab_ = AchievementTab::All;
  int selected_ = 0;
};


}  // namespace

std::unique_ptr<rex::ui::IDialog> MakeDebugMenu(bool russian) {
  return std::make_unique<DebugMenu>(russian);
}

void SetAchievementFont(ImFont* font) {
  achievement_font = font;
}

void ShowAchievements(rex::ui::IUISystem& ui, std::vector<rex::Achievement> achievements,
                      std::unique_ptr<rex::filesystem::IXDBFTitleData> database, bool russian) {
  if (achievement_dialog_open.exchange(true)) {
    return;
  }
  achievement_dialog_back.store(false);
  achievement_scroll_steps.store(0);
  achievement_tab_steps.store(0);
  ui.PostTask([&ui, achievements = std::move(achievements), database = std::move(database),
               russian]() mutable {
    ui.AddDialog(std::make_unique<AchievementsMenu>(std::move(achievements), std::move(database),
                                                    russian));
  });
}

bool FilterAchievementButtons(u16 buttons) {
  using namespace rex::xam;
  static u16 previous_buttons;
  static bool wait_for_release;
  static int held_direction;
  static std::chrono::steady_clock::time_point next_repeat;
  const u16 pressed = buttons & ~previous_buttons;
  previous_buttons = buttons;
  if (!achievement_dialog_open.load()) {
    // Keep B or Start from reaching the pause menu during the closing press.
    held_direction = 0;
    wait_for_release = wait_for_release && buttons != 0;
    return wait_for_release;
  }

  wait_for_release = buttons != 0;
  if (pressed & (kXInputGamepadB | kXInputGamepadStart)) {
    achievement_dialog_back.store(true);
  }
  const int direction = ((buttons & kXInputGamepadDPadDown) != 0) -
                        ((buttons & kXInputGamepadDPadUp) != 0);
  const auto now = std::chrono::steady_clock::now();
  if (direction != held_direction || (direction && now >= next_repeat)) {
    if (direction) achievement_scroll_steps.fetch_add(direction);
    next_repeat = now + (direction != held_direction ? std::chrono::milliseconds(330)
                                                       : std::chrono::milliseconds(90));
    held_direction = direction;
  }
  const int tabs = ((pressed & (kXInputGamepadRightShoulder | kXInputGamepadDPadRight)) != 0) -
                   ((pressed & (kXInputGamepadLeftShoulder | kXInputGamepadDPadLeft)) != 0);
  if (tabs) achievement_tab_steps.fetch_add(tabs);
  return true;
}

}  // namespace hp5
