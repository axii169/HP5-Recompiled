#pragma once
// Set to owner/repository for public builds. No network access while unset.
constexpr wchar_t repo[]=L"axii169/HP5-Recompiled";
constexpr char gameVersion[]="0.7.2 beta";
constexpr char previous071[]="0.7.1 beta";
constexpr char previous070[]="0.7 beta";
constexpr char previousVersion[]="0.6.6 beta";
constexpr std::array<unsigned,3> launcherVersion{0,7,2};
// Keep the main release launcher-only. Publish dependencies as a separate pre-release.
constexpr wchar_t packageTag[]=L"packages-v0.6.6";
constexpr wchar_t mirror[]=L"";
