#include "hp5_framerate.h"
#include "hp5_recomp.h"

#include <algorithm>
#include <bit>
#include <cstring>

#include <rex/gpu/graphics_system.h>
#include <rex/ppc/midasm.h>

namespace {

constexpr u64 kClockUnitsPerSecond = 1000 * 65536;  // 16.16 milliseconds.
constexpr u64 kAttractFramePeriod = (kClockUnitsPerSecond * 1001 + 15000) / 30000;
// The VP6 player sets this flag on successful setup and clears it during teardown.
constexpr u32 kMovieActiveOffset = 0x828E9588 - 0x828E7458;
const rex::gpu::GraphicsSettings* graphics_settings;
thread_local u64 render_rate = 30;
thread_local bool branding_page;
thread_local bool attract_page;
thread_local bool playing_video;
thread_local u32 attract_frame_queue;
thread_local i32 last_attract_frame = -1;

}  // namespace

void hp5::SetFramerateSettings(const rex::gpu::GraphicsSettings& settings) {
  graphics_settings = &settings;
}

void hp5::SetFrameratePage(std::string_view page) {
  branding_page = page == "1.2_EA_Branding" || page == "1.3_WB_Branding";
  attract_page = page == "2.1_Attract_Mode_Trailer";
  if (!attract_page) {
    last_attract_frame = -1;
    attract_frame_queue = 0;
  }
}

// sub_8236A1D0 advances the fixed simulation clock before checking the
// independent render deadline. Override only the latter and wait until
// wall time reaches it, even when the next simulation deadline lies ahead.
REX_MIDASM_HOOK(ScheduleHp5Frame, (PPCRegister& deadline, PPCRegister& available_time,
                                  u64 previous_frame, const u8* clock, const u8* timing)) {
  hp5::recomp::Frame();
  const auto limit = graphics_settings ? graphics_settings->frame_limit.Get() : 0.0;
  const bool movie_active = timing[kMovieActiveOffset] != 0;
  playing_video = movie_active;
  if (branding_page || movie_active) {
    render_rate = 30;
  } else {
    render_rate = limit == 60.0 ? 60 : limit == 30.0 ? 30 : 0;
  }
  u64 elapsed;
  std::memcpy(&elapsed, clock, sizeof(elapsed));
  available_time.u64 = std::min(available_time.u64, std::byteswap(elapsed));
  if (!render_rate) {
    // Render whenever the clock advances, up to the next simulation boundary.
    deadline.u64 = std::max(previous_frame + 1, available_time.u64);
    return;
  }
  const u64 period = attract_page && movie_active
                         ? kAttractFramePeriod
                         : (kClockUnitsPerSecond + render_rate / 2) / render_rate;
  deadline.u64 = previous_frame + period;
}
REX_MIDASM_AT(ScheduleHp5Frame, 0x8236A354, before, r11, r10, r9, r31, r29);

// The trailer's audio clock advances in blocks and can alternate between a
// repeated frame and a skipped frame. Use the next frame while within one
// frame of that clock, and take the native target after a larger discontinuity.
REX_MIDASM_HOOK(PaceHp5AttractVideoFrame, (PPCRegister& target, u32 queue)) {
  if (!attract_page || target.s32 < 0) {
    return;
  }
  const i64 next = static_cast<i64>(last_attract_frame) + 1;
  const i64 requested = target.s32;
  if (queue == attract_frame_queue && last_attract_frame >= 0 &&
      requested >= next - 1 && requested <= next + 1) {
    target.s64 = next;
  }
  attract_frame_queue = queue;
  last_attract_frame = target.s32;
}
REX_MIDASM_AT(PaceHp5AttractVideoFrame, 0x824F62D4, before, r4, r3);

// The original scheduler asserts if simulation runs without drawing.
// Independent pacing deliberately allows that case to return without a frame.
REX_MIDASM_BRANCH(Hp5SimulationWithoutDraw, ()) {
  return true;
}
REX_MIDASM_AT(Hp5SimulationWithoutDraw, 0x8236A42C, before, 0x8236A414);

// The scheduler already paces video. Waiting for the Xbox presentation
// interval as well can delay a frame by one vblank. Host VSync still applies.
REX_MIDASM_HOOK(UseHp5ImmediateGuestPresentation, (PPCRegister& interval)) {
  if (render_rate != 30 || playing_video) {
    interval.u64 = 0x80000000;  // D3DPRESENT_INTERVAL_IMMEDIATE.
  }
}
REX_MIDASM_AT(UseHp5ImmediateGuestPresentation, 0x82404310, before, r4);
