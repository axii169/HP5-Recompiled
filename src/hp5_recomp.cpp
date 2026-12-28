#include "hp5_recomp.h"

#ifdef HP5_RECOMP_ACHIEVEMENTS
#include <atomic>
#include <mutex>
#include <rex/xam/achievement_manager.h>
#include <rl_achievements.h>

namespace {
std::mutex channel;
rex::xam::IAchievementManager* manager{};
rex::ScopeGuard listener;
std::atomic_bool quiet{};
bool subscribed{};
bool debug{};
}

// ReXGlue 0.13.1 uses the same notification event for listeners and the toast.
// Suppress only drawing the toast, never persistence or event delivery.
extern "C" __declspec(dllexport) bool Hp5QuietAchievementToasts() {
  return !hp5::recomp::testing_unlock && quiet.load();
}

namespace hp5::recomp {
void Start(rex::xam::IAchievementManager& achievements) {
  if (!Environment("RL_SESSION") && !Environment("RL_ACH_TEST")) return;
  std::lock_guard lock(channel);
  manager = &achievements;
  const auto catalog = manager->ListAchievements();
  for (const auto& a : catalog)
    rl_ach_native_define(a.id, a.label.c_str(), a.description.c_str(), a.gamerscore);
  rl_ach_init("x360", nullptr, nullptr);
  for (const auto& a : catalog)
    if (manager->IsUnlocked(a.id)) rl_ach_native_earlier(a.id);
}

void Frame() {
  std::lock_guard lock(channel);
  if (!manager) return;
  // Subscribe on the first guest tick. A failed TitleRuntime::Launch can
  // unload the manager immediately, before the app gets its stop callback.
  if (!subscribed) {
    listener = manager->RegisterNotificationCallback([](const rex::xam::AchievementEvent& e) {
      std::lock_guard lock(channel);
      if (manager && !testing_unlock) rl_ach_native(e.achievement.id);
    });
    subscribed = true;
  }
  rl_ach_frame();
  quiet = rl_ach_connected() && rl_ach_quiet_toasts();
}

void SaveLoaded() {
  std::lock_guard lock(channel);
  if (manager) rl_ach_save_loaded();
}

void DebugTools() {
  std::lock_guard lock(channel);
  if (manager && !debug) {
    rl_ach_casual("cheats");
    debug = true;
  }
}

void Stop() {
  std::lock_guard lock(channel);
  if (!manager) return;
  manager = nullptr;
  listener = {};
  subscribed = debug = false;
  quiet = false;
  rl_ach_shutdown();
}
}  // namespace hp5::recomp
#endif
