#include "hp5_input.h"

#ifdef _WIN32
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <string_view>
#include <rex/kernel/guest_memory.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/hook.h>
#include "generated/default/hp5_funcs.h"

namespace {
using Text = std::u16string_view;
struct KeyTexture { const u8* data; int size; bool bc3; };
#ifdef HP5_PORTABLE
constexpr KeyTexture keys[11]{};
constexpr bool pc_icons = false;
#else
#include "hp5_pc_keys.inc"
constexpr bool pc_icons = true;
#endif

struct Pixel { unsigned a, r, g, b; };
Pixel RGB565(unsigned c) {
  return {255, ((c >> 11) & 31)*255/31, ((c >> 5) & 63)*255/63, (c & 31)*255/31};
}

// Decode one texel from the PC game's original BC1/BC3 blocks.
Pixel ReadKey(const KeyTexture& key, int x, int y) {
  const auto block = key.data + (y/4*(key.size/4)+x/4)*(key.bc3 ? 16 : 8);
  const auto c = block + (key.bc3 ? 8 : 0);
  unsigned a = c[0]+256*c[1], b = c[2]+256*c[3];
  const unsigned index = (c[4+y%4] >> (2*(x%4))) & 3;
  bool four = key.bc3 || a>b;
  Pixel p = RGB565(a), q = RGB565(b);
  if (index == 1) p=q;
  if (index >= 2) {
    if (index == 3 && !four) return {};
    const unsigned t = index-1, d = four ? 3 : 2;
    p = {255, (p.r*(d-t)+q.r*t)/d, (p.g*(d-t)+q.g*t)/d, (p.b*(d-t)+q.b*t)/d};
  }
  if (key.bc3) {
    const int bit = 3*(4*(y%4)+x%4);
    const u8* alpha = block+2+bit/8;
    const unsigned i = ((*alpha+(bit%8>5 ? alpha[1]*256 : 0)) >> (bit%8)) & 7;
    const unsigned d = block[0] > block[1] ? 7 : 5;
    p.a = i<2 ? block[i] : i>d ? (i==7 ? 255u : 0u)
          : ((d+1-i)*block[0]+(i-1)*block[1])/d;
  }
  return p;
}

Pixel SonyButton(unsigned id, float x, float y) {
  float ax=std::abs(x), ay=std::abs(y), r=std::hypot(x,y);
  const bool round = id<4 || id==9 || id==10;
  float edge = round ? r-15.f : std::hypot(std::max(0.f,ax-11.f),std::max(0.f,ay-7.f))-4.f;
  if (edge>0) return {};
  if (edge> -1.25f) return {255,200,204,211};
  Pixel dark{255,31,34,43}, white{255,247,247,250};
  if (id==0 && std::max(ax,ay)<8 && std::abs(ax-ay)<2.2f) return {255,122,180,255};
  if (id==1 && std::abs(r-8)<1.5f) return {255,255,111,116};
  if (id==2 && std::abs(std::max(ax,ay)-7.5f)<1.45f) return {255,255,155,222};
  if (id==3 && std::abs(std::max(y-7.f,(ax*1.73f-y-10.f)*.5f))<1.45f)
    return {255,94,237,194};
  if (id<4) return dark;
  if (id==8) {
    // Share / Create, mapped to Back by SDL.
    if ((ax<1.2f && y>=-8 && y<=-3) || (std::abs(ax+y-3)<1.6f && ax>=4 && ax<=8) ||
        (ax<=7 && y>=2 && y<=5)) return white;
    return dark;
  }
  // Five-column lettering for L1/R1, L2/R2 and the sticks.
  constexpr unsigned letters[][7]={{16,16,16,16,16,16,31},{30,17,17,30,20,18,17},
                                   {4,12,4,4,4,4,14},{14,17,1,2,4,8,31}};
  const bool single = id>=9;
  bool right = id==5 || id==7 || id==10;
  int col=int(std::floor(x/2.f+(single ? 2.5f : 5.5f))), row=int(std::floor(y/2.f+3.5f));
  unsigned letter=right;
  if (!single && col>=6) { col-=6;letter=id>=6 ? 3 : 2; }
  if (unsigned(col)<5 && unsigned(row)<7 && (letters[letter][row] & (16>>col))) return white;
  return dark;
}

void FillTile(std::byte* dst, unsigned slot, bool sony) {
  int scale = sony ? 4 : keys[slot].size/32;
  for (int y=0;y<32;++y) for (int x=0;x<32;++x) {
    Pixel sum{};
    for (int j=0;j<scale;++j) for (int i=0;i<scale;++i) {
      auto p = sony ? SonyButton(slot,x+(i+.5f)/scale-16,y+(j+.5f)/scale-16)
                    : ReadKey(keys[slot],x*scale+i,y*scale+j);
      sum.a+=p.a;sum.r+=p.a*p.r;sum.g+=p.a*p.g;sum.b+=p.a*p.b;
    }
    // Xenos 32x32 tiled ARGB8, 8-in-32 endian.
    int micro=((x&7)+((y&14)<<2))*4;
    int o=((micro&~15)<<1)+(micro&15)+((y&1)<<4);
    int offset=((y&16)<<7)+((o&448)<<2)+(((((y&8)>>2)+(x>>3))&3)<<6)+(o&63);
    unsigned w=std::max(1u,sum.a);
    dst[offset]=std::byte(sum.a/(scale*scale));
    dst[offset+1]=std::byte(sum.r/w);
    dst[offset+2]=std::byte(sum.g/w);
    dst[offset+3]=std::byte(sum.b/w);
  }
}

using SetPage = void (*)(unsigned);
SetPage set_page{};
unsigned pc_page{}, active_page{};
std::atomic_bool ps_prompts{};
constexpr unsigned kSonyOffset=16;
}  // namespace

void hp5::PrepareGlyphs(rex::kernel::TitleRuntime& title) {
  active_page=pc_page=0;
#ifdef _WIN32
  auto module=GetModuleHandleW(L"rexgpu-xenos-d3d12.dll");
  set_page=module ? reinterpret_cast<SetPage>(GetProcAddress(module,"Hp5GlyphPage")) : nullptr;
  if (!set_page) return;
  set_page(0);
  auto& memory=title.GetGuestMemory();
  constexpr u32 bytes=2*65536;
  auto address=memory.Allocate(bytes,65536,rex::kernel::GuestProtect::kReadWrite,
                               rex::kernel::GuestHeap::kPhysical);
  if (!address) return;
  auto tiles=memory.GetWritableSpan(*address,bytes);
  if (!tiles) return;
  for(unsigned i=0;i<std::size(keys);++i) {
    if (pc_icons) FillTile(tiles->data()+4096*i,i,false);
    if (i<11) FillTile(tiles->data()+4096*(kSonyOffset+i),i,true);
  }
  pc_page=(*address & 0x1fffffff)>>12;
#endif
}

bool hp5::UsesPlayStation() {
  return ps_prompts.load(std::memory_order_relaxed);
}

void hp5::SelectGlyphs(bool keyboard, bool sony) {
  ps_prompts.store(!keyboard && sony,std::memory_order_relaxed);
  if (!pc_page) return;
  // The driver masks the family flag before binding the physical tile.
  unsigned next = keyboard ? (pc_icons ? pc_page : 0) : sony ? ((pc_page + kSonyOffset) | 0x80000000u) : 0;
  if (active_page!=next) { set_page(next);active_page=next; }
}

namespace {
struct Prompt { Text token, label, icon; };
constexpr Prompt kPrompts[] = {
    {u"BUTTON_START", u"Esc",u"BUTTON_DPAD_LEFT"},
    {u"BUTTON_WAND_OUT", u"LMB",u"BUTTON_WAND_OUT"},
    {u"BUTTON_COMBAT", u"RMB",u"BUTTON_TARGET_RIGHT"},
    {u"BUTTON_SELECT", u"Enter",u"BUTTON_SELECT"},
    {u"BUTTON_RUN", u"Shift",u"BUTTON_TALK"},
    {u"BUTTON_BACK", u"Backspace",u"BUTTON_BACK"},
    {u"BUTTON_TALK", u"Enter",u"BUTTON_SELECT"},
    {u"BUTTON_INTERACT", u"Enter",u"BUTTON_SELECT"},
    {u"BUTTON_SKIPSUBTITLE", u"Enter",u"BUTTON_SELECT"},
    {u"BUTTON_MOVE_CONTROL", u"WASD",u"BUTTON_MOVE_CONTROL"},
    {u"BUTTON_WAND_CONTROL", u"LMB + Mouse",u"BUTTON_WAND_CONTROL"},
    {u"BUTTON_MAP", u"Tab",u"BUTTON_MAP"},
    {u"BUTTON_CYCLE_LEFT", u"Left",u"BUTTON_CYCLE_LEFT"},
    {u"BUTTON_CYCLE_RIGHT", u"Right",u"BUTTON_CYCLE_RIGHT"},
    {u"BUTTON_DPAD", u"Arrow keys",u"BUTTON_DPAD_RIGHT"},
    {u"BUTTON_DPAD_UPDOWN", u"Up / Down",u"BUTTON_DPAD_UPDOWN"},
    {u"BUTTON_DPAD_LEFT", u"Left",u"BUTTON_CYCLE_LEFT"},
    {u"BUTTON_DPAD_RIGHT", u"Right",u"BUTTON_CYCLE_RIGHT"},
    {u"BUTTON_TARGET_LEFT", u"RMB",u"BUTTON_TARGET_RIGHT"},
    {u"BUTTON_TARGET_RIGHT", u"RMB",u"BUTTON_TARGET_RIGHT"},
    {u"BUTTON_PS2_SELECT", u"Tab",u"BUTTON_MAP"},
    {u"BUTTON_MP_BACK", u"Backspace",u"BUTTON_BACK"},
    {u"BUTTON_MP_EXIT", u"Esc",u"BUTTON_DPAD_LEFT"},
    {u"BUTTON_MP_FORWARD", u"Enter",u"BUTTON_SELECT"},
    {u"BUTTON_DISCOVERY_HOLD", u"C",u"BUTTON_TARGET_LEFT"},
    {u"DISCOVERY_LOOKAROUND", u"WASD",u"BUTTON_MOVE_CONTROL"},
    {u"VIEW_BUTTON", u"C",u"BUTTON_TARGET_LEFT"},
};

// Swap the source text for both layout and drawing, so a cached widget can
// change device without reloading its page. The original descriptor is retained.
template <typename Draw>
void WithKeyboardPrompts(PPCContext& ctx, u8* base, u32 descriptor, Draw draw) {
  const bool sony=hp5::UsesPlayStation();
  if ((!hp5::UsesMouseAndKeyboard() && !sony) || !descriptor) {
    draw(ctx, base);
    return;
  }
  const u32 source = REX_LOAD_U32(descriptor + 20);
  if (!source) {
    draw(ctx, base);
    return;
  }

  std::array<char16_t, 768> text;
  size_t length = 0;
  for (; length + 1 < text.size(); ++length) {
    text[length] = static_cast<char16_t>(REX_LOAD_U16(source + static_cast<u32>(length * 2)));
    if (!text[length]) break;
  }
  if (length + 1 == text.size()) {
    draw(ctx, base);
    return;
  }
  const Text original(text.data(), length);
  std::array<char16_t, 896> translated;
  size_t output = 0;
  bool changed = false;
  auto append = [&](Text label, Text icon) {
    if (!pc_icons || !pc_page || sony) {
      if (output+label.size()>=translated.size()) return false;
      std::ranges::copy(label,translated.begin()+output);
      output+=label.size();
    } else {
      if (output+icon.size()+4>=translated.size()) return false;
      for (Text part : {Text(u"\\["),icon,Text(u"\\]")}) {
        std::ranges::copy(part,translated.begin()+output);
        output+=part.size();
      }
    }
    return true;
  };
  const bool title_prompt = original == u"Press START" || original == u"Press Start" ||
                            original == u"Нажмите кнопку START" || original == u"START drücken" ||
                            original == u"Presiona START" || original == u"Appuyer sur START" ||
                            original == u"Premi START";
  for (size_t i = 0; i < original.size() && output < translated.size() - 1;) {
    if (title_prompt && (original.substr(i, 5) == u"START" || original.substr(i, 5) == u"Start")) {
      if (!append(sony ? u"OPTIONS" : u"Enter",u"BUTTON_SELECT")) {
        draw(ctx,base);
        return;
      }
      changed = true;
      i += 5;
      continue;
    }
    if (!sony && original.substr(i, 2) == u"\\[") {
      const size_t end = original.find(u"\\]", i + 2);
      if (end != Text::npos) {
        const auto token = original.substr(i + 2, end - i - 2);
        const auto* prompt = std::ranges::find(kPrompts, token, &Prompt::token);
        if (prompt != std::end(kPrompts) && append(prompt->label,prompt->icon)) {
          i = end + 2;
          changed = true;
          continue;
        }
      }
    }
    translated[output++] = original[i++];
  }
  if (!changed || output == translated.size() - 1) {
    draw(ctx, base);
    return;
  }
  translated[output] = 0;
  const u64 stack = ctx.r1.u64;
  const u32 bytes = static_cast<u32>((2 * (output + 1) + 15) & ~15u);
  ctx.r1.u64 -= bytes + rex::ppc::kRedZone + 16;
  const u32 scratch = ctx.r1.u32 + 16;
  for (size_t i = 0; i <= output; ++i) {
    REX_STORE_U16(scratch + static_cast<u32>(2 * i), translated[i]);
  }
  REX_STORE_U32(descriptor + 20, scratch);
  draw(ctx, base);
  REX_STORE_U32(descriptor + 20, source);
  ctx.r1.u64 = stack;
}

}  // namespace

REX_HOOK_RAW(sub_8238F588) {
  WithKeyboardPrompts(ctx, base, ctx.r4.u32, __imp__sub_8238F588);
}

REX_HOOK_RAW(sub_8238FA40) {
  WithKeyboardPrompts(ctx, base, ctx.r5.u32, __imp__sub_8238FA40);
}
