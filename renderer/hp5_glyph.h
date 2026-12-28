#pragma once
#include "hp5_key_ids.inc"

static std::atomic_uint glyphPage{};
// Zero restores the original console prompts. Each page is an immutable
// 32x32 tile in the title's physical heap, owned for the entire session.
extern "C" __declspec(dllexport) void Hp5GlyphPage(unsigned page) {
  glyphPage.store(page, std::memory_order_release);
}
static unsigned glyphSlot(const uint8_t* tile) {
  if (!tile) return ~0u;
  uint64_t hash=14695981039346656037ULL;
  for (unsigned i=0;i<4096;++i) hash=(hash^tile[i])*1099511628211ULL;
  for (unsigned i=0;i<std::size(glyphHashes);++i)
    if (hash==glyphHashes[i]) return i;
  return ~0u;
}
