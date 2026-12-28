#include "hp5_input.h"
#include "hp5_recomp.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>

#include <rex/hid/input_system.h>
#include <rex/ui/ui_system.h>
#include <rex/xam/input.h>
#include <rex/ppc/hook.h>
#include "generated/default/hp5_funcs.h"

namespace hp5 {
namespace {

using rex::MouseButton;
using rex::PointerMode;
using rex::VirtualKey;
using namespace rex::xam;

enum Key : u32 {
  kForward = 1 << 0,
  kBack = 1 << 1,
  kLeft = 1 << 2,
  kRight = 1 << 3,
  kRun = 1 << 4,
  kConfirm = 1 << 5,
  kCancel = 1 << 6,
  kPause = 1 << 7,
  kMap = 1 << 8,
  kDiscovery = 1 << 9,
  kMenuUp = 1 << 10,
  kMenuDown = 1 << 11,
  kMenuLeft = 1 << 12,
  kMenuRight = 1 << 13,
  kCast = 1 << 14,
  kTarget = 1 << 15,
};

struct InputSession {
  rex::hid::IInputSystem* input = nullptr;
  rex::ui::IUISystem* ui = nullptr;
  X_INPUT_GAMEPAD last_pad{};
  X_INPUT_GAMEPAD last_result{};
  u32 last_keys = 0;
  u32 packet = 0;
  bool mouse_and_keyboard = false;
  bool pointer_locked = false;
  bool sony = false;
  bool allow_motors = false;
  std::chrono::steady_clock::time_point next_pad_query{};
  std::chrono::steady_clock::time_point rumble_until{};
  bool menu_hover = false;
  bool menu_click = false;
  rex::PointerState menu_pointer{};
  rex::PointerDelta gesture{};
  std::chrono::steady_clock::time_point gesture_expires{};
  std::chrono::steady_clock::time_point cast_started{};
  float cast_travel = 0.0f;
  float cast_vertical = 0.0f;
  std::chrono::steady_clock::time_point last_cast_motion{};
  std::chrono::steady_clock::time_point vertical_flick{};
  i16 flick_axis = 0;
};
InputSession session;
std::atomic<bool> keyboard_prompts;

constexpr u32 kPauseRows = 0x828ABA90;
constexpr u32 kOptionsRows = 0x82889980;
constexpr u32 kMenuGroupVtable = 0x820C8640;

struct MenuPlacement {
  u32 group;
  float xx, xy, yx, yy, x, y;

  bool ToLocal(float& screen_x, float& screen_y) const {
    const float determinant = xx * yy - xy * yx;
    if (!std::isfinite(determinant) || std::abs(determinant) < 0.0001f) return false;
    const float dx = screen_x - x;
    const float dy = screen_y - y;
    screen_x = (yy * dx - yx * dy) / determinant;
    screen_y = (xx * dy - xy * dx) / determinant;
    return true;
  }
};

// The renderer passes the parent matrix to each menu group. The input callback
// only receives the group, whose coordinates are relative to that matrix.
thread_local std::array<MenuPlacement, 32> menu_placements{};
thread_local size_t next_menu_placement{};

bool GamepadUsed(const X_INPUT_GAMEPAD& pad, const X_INPUT_GAMEPAD& previous) {
  const auto stick_used = [](i16 axis, i16 last, int deadzone) {
    return std::abs(static_cast<int>(axis)) > deadzone &&
           (std::abs(static_cast<int>(last)) <= deadzone ||
            std::abs(static_cast<int>(axis) - last) >= 4800);
  };
  return (u16(pad.buttons) & ~u16(previous.buttons)) ||
         (pad.left_trigger > kXInputGamepadTriggerThreshold &&
          previous.left_trigger <= kXInputGamepadTriggerThreshold) ||
         (pad.right_trigger > kXInputGamepadTriggerThreshold &&
          previous.right_trigger <= kXInputGamepadTriggerThreshold) ||
         stick_used(pad.thumb_lx, previous.thumb_lx, kXInputGamepadLeftThumbDeadzone) ||
         stick_used(pad.thumb_ly, previous.thumb_ly, kXInputGamepadLeftThumbDeadzone) ||
         stick_used(pad.thumb_rx, previous.thumb_rx, kXInputGamepadRightThumbDeadzone) ||
         stick_used(pad.thumb_ry, previous.thumb_ry, kXInputGamepadRightThumbDeadzone);
}

u32 ReadKeys(const rex::hid::IInputSystem& input) {
  auto down = [&](VirtualKey key) { return input.IsKeyDown(key); };
  u32 keys = 0;
  if (!down(VirtualKey::kControl) && !down(VirtualKey::kMenu)) {
    if (down(VirtualKey::kW)) keys |= kForward;
    if (down(VirtualKey::kS)) keys |= kBack;
    if (down(VirtualKey::kA)) keys |= kLeft;
    if (down(VirtualKey::kD)) keys |= kRight;
    if (down(VirtualKey::kShift)) keys |= kRun;
    if (down(VirtualKey::kReturn) || down(VirtualKey::kSpace)) keys |= kConfirm;
    if (down(VirtualKey::kBack)) keys |= kCancel;
    if (down(VirtualKey::kEscape)) keys |= kPause;
    if (down(VirtualKey::kTab)) keys |= kMap;
    if (down(VirtualKey::kC)) keys |= kDiscovery;
    if (down(VirtualKey::kUp)) keys |= kMenuUp;
    if (down(VirtualKey::kDown)) keys |= kMenuDown;
    if (down(VirtualKey::kLeft)) keys |= kMenuLeft;
    if (down(VirtualKey::kRight)) keys |= kMenuRight;
  }
  if (input.IsButtonDown(MouseButton::kLeft)) keys |= kCast;
  if (input.IsButtonDown(MouseButton::kRight)) keys |= kTarget;
  return keys;
}

void ApplyGesture(X_INPUT_GAMEPAD& pad, rex::PointerDelta mouse) {
  const auto now = std::chrono::steady_clock::now();
  const float amount = std::hypot(mouse.dx, mouse.dy);
  if (amount >= 1.0f) {
    // Xbox gesture detection samples a stick deflection. A mouse reports motion
    // in bursts, including empty samples between packets from the device.
    const float scale = std::min(32767.0f / amount, 24000.0f);
    session.gesture = {mouse.dx * scale, -mouse.dy * scale};
    session.gesture_expires = now + std::chrono::milliseconds(42);
  }
  if (now < session.gesture_expires) {
    pad.thumb_rx = static_cast<i16>(session.gesture.dx);
    pad.thumb_ry = static_cast<i16>(session.gesture.dy);
  }
}

void FinishMouseCast(rex::PointerDelta mouse, u16& buttons) {
  const auto now = std::chrono::steady_clock::now();
  const float travel = session.cast_travel + std::hypot(mouse.dx, mouse.dy);
  const float vertical = session.cast_vertical + mouse.dy;
  if (travel < 4.0f && now - session.cast_started < std::chrono::milliseconds(250)) {
    buttons |= kXInputGamepadY;
  } else if (travel >= 12.0f && std::abs(vertical) >= travel * 0.94f &&
             now - session.last_cast_motion < std::chrono::milliseconds(150)) {
    // PC Accio/Depulso use one flick. Xbox expects two stick deflections
    // separated by neutral. The held stroke has already supplied the first.
    session.vertical_flick = now + std::chrono::milliseconds(58);
    session.flick_axis = vertical > 0.0f ? -32767 : 32767;
  }
}

X_INPUT_GAMEPAD TranslateKeys(u32 keys, u32 previous, rex::PointerDelta mouse,
                             std::string_view page) {
  X_INPUT_GAMEPAD pad{};
  u16 buttons = 0;
  if (keys & kMap) buttons |= kXInputGamepadBack;
  if (page == "9.0_Game") {
    const int x = bool(keys & kRight) - bool(keys & kLeft);
    const int y = bool(keys & kForward) - bool(keys & kBack);
    const int speed = x && y ? 23170 : 32767;
    pad.thumb_lx = static_cast<i16>(x * speed);
    pad.thumb_ly = static_cast<i16>(y * speed);
    if (keys & kRun) buttons |= kXInputGamepadA;
    if (keys & kConfirm) buttons |= kXInputGamepadX;
    if (keys & kDiscovery) buttons |= kXInputGamepadB;
    if (keys & kPause) buttons |= kXInputGamepadStart;
    if (keys & kTarget) {
      buttons |= kXInputGamepadRightShoulder;
      pad.right_trigger = 255;
    }
    const bool casting = (keys & kCast) != 0;
    const bool was_casting = (previous & kCast) != 0;
    if (casting) {
      if (!was_casting) {
        session.cast_started = std::chrono::steady_clock::now();
        session.cast_travel = 0.0f;
        session.cast_vertical = 0.0f;
        session.last_cast_motion = {};
        session.vertical_flick = {};
      }
      const float travel = std::hypot(mouse.dx, mouse.dy);
      session.cast_travel += travel;
      session.cast_vertical += mouse.dy;
      if (travel >= 1.0f) {
        session.last_cast_motion = std::chrono::steady_clock::now();
      }
      ApplyGesture(pad, mouse);
    } else if (keys & kTarget) {
      ApplyGesture(pad, mouse);
    } else {
      session.gesture_expires = {};
      if (was_casting) FinishMouseCast(mouse, buttons);
      const auto now = std::chrono::steady_clock::now();
      if (now >= session.vertical_flick &&
          now - session.vertical_flick < std::chrono::milliseconds(75)) {
        pad.thumb_ry = session.flick_axis;
      }
    }
  } else {
    session.vertical_flick = {};
    if (keys & kMenuUp) buttons |= kXInputGamepadDPadUp;
    if (keys & kMenuDown) buttons |= kXInputGamepadDPadDown;
    if (keys & kMenuLeft) buttons |= kXInputGamepadDPadLeft;
    if (keys & kMenuRight) buttons |= kXInputGamepadDPadRight;
    if (keys & kCancel) buttons |= kXInputGamepadB;
    if (keys & kPause) {
      buttons |= page == "10.0_Paused" ? kXInputGamepadStart : kXInputGamepadB;
    }
    // Keep a title-screen confirmation from accepting the first item on the next screen.
    const bool title = page.empty() || page == "TitleScreen" ||
                       page == "0.0_GamerTagSignIn" || page == "2.1_Attract_Mode_Trailer";
    const u32 confirm = title ? (kConfirm | kCast) : kConfirm;
    if ((keys & ~previous) & confirm) {
      buttons |= title ? kXInputGamepadStart : kXInputGamepadA;
    }
  }
  pad.buttons = buttons;
  return pad;
}

}  // namespace

void PrepareInput(rex::hid::IInputSystem& input, rex::ui::IUISystem& ui) {
  input.SetPointerMode(PointerMode::kFree);
  session = {.input = &input, .ui = &ui};
  keyboard_prompts.store(false, std::memory_order_relaxed);
}

bool UsesMouseAndKeyboard() {
  return keyboard_prompts.load(std::memory_order_relaxed);
}

void VibrationChanged(bool enabled) {
  if (!session.input) return;
  const bool pulse = enabled && session.allow_motors;
  (void)session.input->SetVibration(0, pulse ? rex::hid::PadVibration{16000, 9000}
                                             : rex::hid::PadVibration{});
  session.rumble_until = pulse ? std::chrono::steady_clock::now() + std::chrono::milliseconds(135)
                               : std::chrono::steady_clock::time_point{};
}

void UpdateInput(X_INPUT_STATE& state, std::string_view page) {
  auto* input = session.input;
  if (!input) return;

  const bool available = session.ui->IsFocused() && !session.ui->IsExclusiveInputActive();
  const auto motion = input->TakeMotion();
  const bool moved = input->TakePointerMoved() || motion.dx != 0.0f || motion.dy != 0.0f;
  const u32 keys = available ? ReadKeys(*input) : 0;
  const bool pad_used = GamepadUsed(state.gamepad, session.last_pad);
  const auto now = std::chrono::steady_clock::now();
  if ((pad_used && session.mouse_and_keyboard) || now >= session.next_pad_query) {
    using rex::hid::PadType;
    const auto info = input->GetPadInfo(0);
    session.sony = info && (info->vendor == 0x054c || info->type == PadType::kPS3 ||
                            info->type == PadType::kPS4 || info->type == PadType::kPS5);
    if (!info) session.sony = recomp::Environment("RECOMPLAUNCHER_PAD", "playstation");
    session.next_pad_query = now + std::chrono::milliseconds(750);
  }
  if (pad_used) {
    session.mouse_and_keyboard = false;
  } else if (available && ((keys & ~session.last_keys) || moved)) {
    session.mouse_and_keyboard = true;
  }
  session.last_pad = state.gamepad;
  keyboard_prompts.store(session.mouse_and_keyboard, std::memory_order_relaxed);
  const bool keyboard = available && session.mouse_and_keyboard;
  SelectGlyphs(session.mouse_and_keyboard, session.sony);
  const bool allow_motors = available && !keyboard;
  if ((!allow_motors && session.allow_motors) ||
      (session.rumble_until != std::chrono::steady_clock::time_point{} && now >= session.rumble_until)) {
    VibrationChanged(false);
  }
  session.allow_motors = allow_motors;
  const bool locked = keyboard && page == "9.0_Game";
  if (locked != session.pointer_locked) {
    input->SetPointerMode(locked ? PointerMode::kLocked : PointerMode::kFree);
    session.pointer_locked = locked;
  }
  if (keyboard) {
    state.gamepad = TranslateKeys(keys, session.last_keys, motion, page);
  } else {
    session.gesture_expires = {};
    session.vertical_flick = {};
  }
  session.menu_hover = keyboard && !locked && (moved || (keys & kCast));
  session.menu_click = keyboard && !locked && ((keys & ~session.last_keys) & kCast);
  if (session.menu_hover) session.menu_pointer = input->GetPointer();
  session.last_keys = keys;
  if (std::memcmp(&state.gamepad, &session.last_result, sizeof(state.gamepad)) != 0) {
    session.last_result = state.gamepad;
    ++session.packet;
  }
  state.packet_number = session.packet;
}

REX_HOOK_RAW(sub_8233B4C8) {
  const u32 group = ctx.r3.u32;
  const u32 parent = ctx.r5.u32;
  if (parent && REX_LOAD_U8(group + 100) && REX_LOAD_U32(group) == kMenuGroupVtable) {
    const auto load_float = [&](u32 offset) {
      return std::bit_cast<float>(REX_LOAD_U32(parent + offset));
    };
    auto entry = std::ranges::find(menu_placements, group, &MenuPlacement::group);
    if (entry == menu_placements.end()) {
      entry = menu_placements.begin() + next_menu_placement;
      next_menu_placement = (next_menu_placement + 1) % menu_placements.size();
    }
    *entry = {group, load_float(0), load_float(4), load_float(16), load_float(20),
              load_float(48), load_float(52)};
  }
  __imp__sub_8233B4C8(ctx, base);
}

REX_HOOK_RAW(sub_8233B600) {
  const u32 group = ctx.r3.u32;
  const u32 user = ctx.r6.u32;
  const auto& pointer = session.menu_pointer;
  if (!session.menu_hover || !pointer.has_position || !pointer.window_width ||
      !pointer.window_height || user >= 4) {
    __imp__sub_8233B600(ctx, base);
    return;
  }

  const auto load_float = [&](u32 address) { return std::bit_cast<float>(REX_LOAD_U32(address)); };
  constexpr float kCanvasWidth = 800.0f;
  constexpr float kCanvasHeight = 450.0f;
  const float scale = std::min(pointer.window_width / kCanvasWidth,
                               pointer.window_height / kCanvasHeight);
  float x = (pointer.x - (pointer.window_width - kCanvasWidth * scale) * 0.5f) / scale;
  float y = (pointer.y - (pointer.window_height - kCanvasHeight * scale) * 0.5f) / scale;
  const bool options = group == kOptionsRows;
  if (group != kPauseRows && !options && REX_LOAD_U32(group) == kMenuGroupVtable) {
    const auto placement = std::ranges::find(menu_placements, group, &MenuPlacement::group);
    if (placement == menu_placements.end() || !placement->ToLocal(x, y)) {
      __imp__sub_8233B600(ctx, base);
      return;
    }
  }
  // The pause column is drawn inside a translated parent. Options rows
  // retain their original button heights after the spacing is compacted.
  const float group_x = load_float(group + 64) + (group == kPauseRows ? 90.0f : 0.0f);
  const float group_y = load_float(group + 68) + (group == kPauseRows ? 100.0f : 0.0f);
  const bool left_arrow = options && std::abs(x - 428.0f) < 26.0f;
  const bool right_arrow = options && std::abs(x - 705.0f) < 26.0f;
  const u32 list = REX_LOAD_U32(group + 80);
  u32 hit = 0;
  bool hit_selector = false;
  float closest = kCanvasHeight;
  for (u32 node = list ? REX_LOAD_U32(list) : 0, count = 0; node && count < 64;
       ++count, node = REX_LOAD_U32(node + 4)) {
    const u32 widget = REX_LOAD_U32(node);
    if (!widget || !REX_LOAD_U8(widget + 100)) continue;
    const float left = group_x + load_float(widget + 64);
    const float top = group_y + load_float(widget + 68);
    const float width = load_float(widget + 88);
    const float height = load_float(widget + 92);
    const bool over_arrow = count > 0 && (left_arrow || right_arrow);
    const float distance = std::abs(y - (top + height * 0.5f));
    if ((over_arrow || (x >= left && x < left + width)) &&
        distance < height * 0.5f && distance < closest) {
      hit = widget;
      hit_selector = over_arrow;
      closest = distance;
    }
  }
  if (hit && hit != REX_LOAD_U32(group + 152)) {
    const auto original = ctx;
    const auto fpscr = ctx.fpscr.GetCSR();
    ctx.r4.u64 = hit;
    ctx.r5.u64 = 1;  // Update the original selection marker and callbacks.
    sub_8233A118(ctx, base);
    ctx = original;
    ctx.fpscr.SetCSR(fpscr);
  }
  constexpr u32 kActivate = 0x00C00000;
  const bool alternate_controls = REX_LOAD_U8(group + 508) != 0;
  const u32 action = hit_selector && left_arrow ? (alternate_controls ? 0xC0 : 0x0C000000)
                     : hit_selector && right_arrow ? (alternate_controls ? 0x30 : 0x03000000)
                     : kActivate;
  const u32 callback = hit_selector ? (left_arrow ? 140 : 144) : 128;
  if (hit && session.menu_click && REX_LOAD_U32(group + callback)) {
    session.menu_click = false;
    const u32 address = 0x8274B440 + user * 16 + 8;
    const u32 buttons = REX_LOAD_U32(address);
    REX_STORE_U32(address, buttons | action);
    __imp__sub_8233B600(ctx, base);
    REX_STORE_U32(address, buttons);
  } else {
    __imp__sub_8233B600(ctx, base);
  }
}

// Preserve the two intensities selected by the original title. Ignore
// feedback while the mouse owns input or the window is in the background.
REX_HOOK_RAW(sub_82414F78) {
  if (ctx.r3.u32 == 0 && session.input) {
    if (!session.allow_motors) ctx.f1.f64 = ctx.f2.f64 = 0;
    else if (session.rumble_until != std::chrono::steady_clock::time_point{}) {
      if (ctx.f1.f64 == 0 && ctx.f2.f64 == 0) return;
      session.rumble_until = {};
    }
  }
  __imp__sub_82414F78(ctx, base);
}
}  // namespace hp5
