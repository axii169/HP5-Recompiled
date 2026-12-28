#pragma once

#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>
#include <stdexcept>
#include <cstring>
#include <algorithm>
#include <cstdint>
#include <system_error>
#ifdef _WIN32
#include <windows.h>
#include <compressapi.h>
#pragma comment(lib, "cabinet.lib")
#endif

namespace hp5::text {
namespace fs = std::filesystem;
inline std::string SystemLanguage() {
#if defined(_WIN32) && !defined(HP5_PORTABLE)
  if (PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN) return "ru";
#endif
  return "en";
}

#ifdef _WIN32
using Bytes = std::span<const unsigned char>;
inline void Require(bool ok) {
  if (!ok) throw std::runtime_error("Incompatible HP5 text pack or archive");
}
struct Reader {
  Bytes rest;
  Bytes take(size_t size) {
    Require(size <= rest.size());
    auto s = rest.first(size);
    rest = rest.subspan(size);
    return s;
  }
  uint32_t word() {
    uint32_t value;
    memcpy(&value, take(4).data(), 4);
    return value;
  }
  uint32_t big() { return _byteswap_ulong(word()); }
};

inline Bytes GetPack(const std::string& lang, const std::string& voice, uint32_t& size) {
  auto module = GetModuleHandleW(nullptr);
  auto resource = FindResourceW(module, MAKEINTRESOURCEW(210), MAKEINTRESOURCEW(10));
  Require(resource != nullptr);
  auto p = static_cast<const unsigned char*>(LockResource(LoadResource(module, resource)));
  Require(p != nullptr);
  Reader r{{p, SizeofResource(module, resource)}};
  Require(!memcmp(r.take(6).data(), "HP5T01", 6));
  const auto code = lang + voice;
  Require(code.size() == 4);
  while (!r.rest.empty()) {
    const bool selected = !memcmp(r.take(4).data(), code.data(), 4);
    size = r.word();
    auto block = r.take(r.word());
    if (selected) return block;
  }
  throw std::runtime_error("Missing HP5 language");
}

inline std::vector<unsigned char> Unpack(Bytes block, uint32_t size) {
  Require(size && size < 64 * 1024 * 1024);
  std::vector<unsigned char> data(size);
  DECOMPRESSOR_HANDLE decoder{};
  Require(CreateDecompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &decoder));
  SIZE_T written = 0;
  auto ok = Decompress(decoder, const_cast<unsigned char*>(block.data()), block.size(),
                       data.data(), data.size(), &written);
  CloseDecompressor(decoder);
  Require(ok && written == size);
  return data;
}

// The voice banks keep their original offsets. Only the BIG directory and an
// aligned tail of replacement text records change. Never write to linked files.
inline fs::path Prepare(const fs::path& root, const std::string& lang, const std::string& voice) {
  const auto assets = root / "assets";
  const auto source = voice == "ru" ? assets / "ru" : assets;
  const auto dir = root / "cache" / "hp5-text";
  constexpr const char* files[]{"default.xex", "data.big", "data2.big", "data3.big",
                                "movies.big", "movies2.big", "music.big"};
  uint32_t size = 0;
  auto block = GetPack(lang, voice, size);
  auto data = Unpack(block, size);
  Reader reader{data};
  struct Delta { Bytes original, header, tail; };
  Delta deltas[std::size(files)]{};
  while (!reader.rest.empty()) {
    auto i = reader.big(), base_size = reader.big(), n = reader.big(), extra = reader.big();
    Require(i >= 1 && i <= 3 && n >= 16 && n <= base_size && deltas[i].header.empty());
    Require(fs::file_size(source / files[i]) == base_size);
    deltas[i] = {reader.take(n), reader.take(n), reader.take(extra)};
  }
  uint64_t signature = 14695981039346656037ull;
  for (auto b : block) signature = (signature ^ b) * 1099511628211ull;
  std::string key = lang + voice + std::to_string(signature);
  bool valid = true;
  for (size_t i = 0; i < std::size(files); ++i) {
    const auto src = source / files[i], dst = dir / files[i];
    key += "-" + std::to_string(fs::last_write_time(src).time_since_epoch().count());
    valid = valid && fs::is_regular_file(dst) &&
            fs::file_size(dst) == fs::file_size(src) + deltas[i].tail.size();
  }
  const auto stamp = dir / "complete";
  std::string previous;
  if (valid && (std::ifstream(stamp) >> previous) && previous == key) return dir;
  fs::create_directories(dir);
  // A failed or interrupted switch must never claim that a partial cache is ready.
  if (fs::is_regular_file(stamp)) fs::remove(stamp);
  for (size_t i = 0; i < std::size(files); ++i) {
    const auto src = source / files[i], dst = dir / files[i];
    const auto& delta = deltas[i];
    if (fs::is_regular_file(dst)) fs::remove(dst);
    if (delta.header.empty()) {
      std::error_code error;
      fs::create_hard_link(src, dst, error);
      if (error) fs::copy_file(src, dst);
      continue;
    }
    std::ifstream in(src, std::ios::binary);
    std::vector<unsigned char> header(delta.original.size());
    in.read(reinterpret_cast<char*>(header.data()), header.size());
    Require(in.good() && std::equal(header.begin(), header.end(), delta.original.begin()));
    fs::copy_file(src, dst);
    std::fstream out(dst, std::ios::in | std::ios::out | std::ios::binary);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.write(reinterpret_cast<const char*>(delta.header.data()), delta.header.size());
    out.seekp(0, std::ios::end);
    out.write(reinterpret_cast<const char*>(delta.tail.data()), delta.tail.size());
    out.close();
  }
  std::ofstream ready(stamp);
  ready << key;
  ready.close();
  Require(ready.good());
  return dir;
}
#endif
}  // namespace hp5::text
