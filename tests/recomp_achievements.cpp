// Offline bridge regression. Use ReXGlue's real manager with no save path
// and the SDK's Test Mode. Never attach these test events to a live session.
#include "hp5_recomp.h"
#include "xam/achievement_manager.h"
#include <fstream>
#include <iostream>

int main() {
  if (_putenv_s("RL_SESSION", "") || _putenv_s("RL_ACH_TEST", "1") ||
      _putenv_s("RL_ACH_TEST_LOG", "hp5-bridge-test.log")) return 2;
  using namespace rex::xam;
  using namespace hp5::recomp;
  AchievementManager achievements;
  for (unsigned id : {1, 2, 3, 4}) {
    rex::Achievement item{};
    item.id = id;
    item.label = "Bridge test";
    item.gamerscore = 5;
    if (!achievements.RegisterAchievement(item)) return 3;
  }
  auto earn = [&](unsigned id) {
    return achievements.UnlockAchievement(id, AchievementNotification::kShow);
  };
  earn(1);
  Start(achievements);
  Frame();
  SaveLoaded();
  earn(2);
  earn(2);
  DebugTools();
  testing_unlock = true;
  earn(3);
  testing_unlock = false;
  earn(4);
  Frame();
  Stop();

  std::ifstream in("hp5-bridge-test.log");
  std::string log((std::istreambuf_iterator<char>(in)), {});
  std::cout << log;
  if (!log.contains("Native achievement 1 (already had it") ||
      !log.contains("Save loaded") || !log.contains("Casual (cheats)") ||
      !log.contains("Native achievement 2") || log.contains("Native achievement 3") ||
      !log.contains("Native achievement 4") ||
      log.find("Native achievement 2") != log.rfind("Native achievement 2")) return 1;
  return 0;
}
