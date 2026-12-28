#pragma once

#include <memory>
#include <vector>

#include <rex/title.h>

struct ImFont;
namespace rex::filesystem {
class IXDBFTitleData;
}

namespace rex::ui {
class IDialog;
class IUISystem;
}

namespace rex::xam {
class IAchievementManager;
}

namespace hp5 {
rex::xam::IAchievementManager* GetDebugAchievementManager();
std::unique_ptr<rex::ui::IDialog> MakeDebugMenu(bool russian);
void LocalizeAchievementCatalog(std::vector<rex::Achievement>& achievements);
void SetAchievementFont(ImFont* font);
void ShowAchievements(rex::ui::IUISystem& ui, std::vector<rex::Achievement> achievements,
                      std::unique_ptr<rex::filesystem::IXDBFTitleData> database, bool russian);
bool FilterAchievementButtons(u16 buttons);
}
