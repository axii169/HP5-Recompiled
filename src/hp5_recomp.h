#pragma once

#include <cstdlib>
#include <string_view>

namespace rex::xam { class IAchievementManager; }

namespace hp5::recomp {
inline bool Environment(const char* name, std::string_view expected = {}) {
#ifdef _WIN32
  char* value = nullptr;
  if (_dupenv_s(&value, nullptr, name) || !value) return false;
  const bool matches = *value && (expected.empty() || expected == value);
  std::free(value);
  return matches;
#else
  const auto* value = std::getenv(name);
  return value && *value && (expected.empty() || expected == value);
#endif
}

inline thread_local bool testing_unlock{};
#ifdef HP5_RECOMP_ACHIEVEMENTS
void Start(rex::xam::IAchievementManager& manager);
void Frame();
void SaveLoaded();
void DebugTools();
void Stop();
#else
inline void Start(rex::xam::IAchievementManager&) {}
inline void Frame() {}
inline void SaveLoaded() {}
inline void DebugTools() {}
inline void Stop() {}
#endif
}  // namespace hp5::recomp
