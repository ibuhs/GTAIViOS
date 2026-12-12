// Grand Theft Auto IV: game-specific host code.
//
// Every address belongs to default.xex 0.0.0.5 (title 545407F2, media 6AC07221),
// as pinned in disc-manifest.json.

#include "gtaiv_pch.h"

#include <pthread.h>
#include <sched.h>
#include <time.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <rex/logging/log_category.h>

// A script command that turns a character: r3 is the character's handle, f1 the heading in
// degrees. On foot it writes the heading into the character. In a vehicle it ends in a tail call
// to the vehicle's own function (the fourth in its table) with the heading in radians. ReXGlue
// 0.13.1 took that tail call for a switch, read a null target and compiled it to a trap, so the
// game would stop as soon as a mission turned a character who was sitting in a vehicle. This hook
// does the vehicle case itself and leaves the rest to the translated function.
REX_EXTERN(__imp__sub_8257EBF8);
REX_HOOK_RAW(sub_8257EBF8) {
  const auto load_float = [base](uint32_t address) {
    return std::bit_cast<float>(static_cast<uint32_t>(REX_LOAD_U32(address)));
  };
  // The character pool: storage, one flag byte per slot, slot size. The handle is the slot number
  // and the flag byte it was issued with.
  const uint32_t handle = ctx.r3.u32;
  const int32_t slot = static_cast<int32_t>(handle) >> 8;
  const uint32_t pool = REX_LOAD_U32(0x83137C50);
  if (static_cast<uint8_t>(REX_LOAD_U8(REX_LOAD_U32(pool + 4) + slot)) == (handle & 0xFF)) {
    const uint32_t character = REX_LOAD_U32(pool) + REX_LOAD_U32(pool + 12) * slot;
    const uint32_t vehicle =
        character && (REX_LOAD_U32(character + 568) & 0x20000000) ? REX_LOAD_U32(character + 2656) : 0;
    if (vehicle) {
      ctx.fpscr.DisableFlushMode();
      const float zero = load_float(0x82000BFC);
      const float full_turn = load_float(0x8200A6DC);
      const float radians_per_degree = load_float(0x820AE68C);
      float heading = static_cast<float>(ctx.f1.f64);
      if (heading < zero) heading += full_turn;
      if (heading > full_turn) heading -= full_turn;
      ctx.f1.f64 = heading * radians_per_degree;
      ctx.r3.u64 = vehicle;
      ctx.r10.u64 = REX_LOAD_U32(vehicle);
      return rex::ppc::ResolveFunction(REX_LOAD_U32(ctx.r10.u32 + 12))(ctx, base);
    }
  }
  __imp__sub_8257EBF8(ctx, base);
}

namespace {

// Display refreshes from one picture to the next: 2 is 30 FPS at 60 Hz. GTAIV_FRAME_INTERVAL=0 in
// the environment leaves the game's own pacing.
uint32_t FrameInterval() {
  static const uint32_t interval = [] {
    const char* text = std::getenv("GTAIV_FRAME_INTERVAL");
    return static_cast<uint32_t>(text ? std::clamp(std::atoi(text), 0, 4) : 2);
  }();
  return interval;
}

// Pictures the render thread may have waiting: the game has three display buffers. With two, a
// late frame on one thread stalled the others.
constexpr uint32_t kWaitingPictures = 3;

}  // namespace

// A frame passes through three threads in turn: the game's main and render threads and the
// renderer's command thread. They start without a scheduling class, so iOS may run them on its
// slow cores. This asks for the class of work the screen is waiting on, once per thread.
void MarkFrameThread(const char* role) {
  thread_local bool marked = false;
  if (marked) {
    return;
  }
  marked = true;
  const int result = pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
  REXLOG_INFO("Frame thread {}: {}", role, result ? std::strerror(result) : "marked user-interactive");
}

// The game asks Direct3D for 30 FPS (two refreshes a picture), but its own swap callback then
// replaces the refresh Direct3D chose with the next one available. The console was rarely ahead
// of 30 FPS, so it made little difference there. A phone runs the city at 36 to 42 FPS, so some
// pictures stay up for one refresh and others for two, and motion jerks although no frame is
// late. This keeps the callback's choice for late pictures and holds early ones for the interval.
// r3 is the swap record: +12 the refresh of the picture before, +20 the refresh for this one.
REX_EXTERN(__imp__sub_82850778);
REX_HOOK_RAW(sub_82850778) {
  MarkFrameThread("GPU commands");
  const uint32_t record = ctx.r3.u32;
  __imp__sub_82850778(ctx, base);
  const uint32_t earliest = REX_LOAD_U32(record + 12) + FrameInterval();
  if (static_cast<int32_t>(REX_LOAD_U32(record + 20) - earliest) < 0) {
    REX_STORE_U32(record + 20, earliest);
  }
}

// Presents a frame, on the render thread. Nothing kept this thread from running ahead of the
// display except Direct3D's limit of 15 waiting pictures, in a loop that spins a whole core here.
// Waiting first until a display buffer is free paces the game by the display, and the thread
// sleeps. The device holds the pictures submitted (+16544) and shown (+16552).
REX_EXTERN(__imp__sub_828507F8);
REX_HOOK_RAW(sub_828507F8) {
  MarkFrameThread("render");
  if (FrameInterval() != 0) {
    using Clock = std::chrono::steady_clock;
    const uint32_t device = REX_LOAD_U32(0x83124AF4);
    // The limit is for a display that has stopped (the app in the background).
    const auto limit = Clock::now() + std::chrono::milliseconds(250);
    while (REX_LOAD_U32(device + 16544) - REX_LOAD_U32(device + 16552) >= kWaitingPictures &&
           Clock::now() < limit) {
      const timespec pause = {0, 250000};
      nanosleep(&pause, nullptr);
    }
  }
  __imp__sub_828507F8(ctx, base);
}

// Direct3D's other waits for the GPU (ring buffer space, fences) call this check in a loop. Its
// pause of 32 db16cyc instructions, about 2,000 cycles on the console, translates to nothing, so
// a waiting thread spun a whole core. A check that says "keep waiting" yields for the first
// millisecond of a wait and then sleeps 0.1 ms. r3 is the wait record, +20 its starting time.
REX_EXTERN(__imp__sub_829CFED0);
REX_HOOK_RAW(sub_829CFED0) {
  using Clock = std::chrono::steady_clock;
  thread_local uint32_t wait_record = 0;
  thread_local uint32_t wait_started_tb = 0;
  thread_local Clock::time_point wait_started;
  const uint32_t record = ctx.r3.u32;
  __imp__sub_829CFED0(ctx, base);
  if (ctx.r3.u32 == 0) {
    return;
  }
  const uint32_t started_tb = REX_LOAD_U32(record + 20);
  const auto now = Clock::now();
  if (record != wait_record || started_tb != wait_started_tb) {
    wait_record = record;
    wait_started_tb = started_tb;
    wait_started = now;
  }
  if (now - wait_started < std::chrono::milliseconds(1)) {
    sched_yield();
  } else {
    const timespec pause = {0, 100000};
    nanosleep(&pause, nullptr);
  }
}
