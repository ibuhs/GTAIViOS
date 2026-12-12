// Runs the game's own cheats on request from the host, without dialing them on the in-game phone.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

namespace {

// The game's cheat table has sixteen entries; the script command ACTIVATE_CHEAT takes the index.
constexpr int kCheatCount = 16;
std::atomic<int> pending_cheat{-1};

uint32_t LoadWord(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, sizeof(value));
  return __builtin_bswap32(value);
}

// The cheats act on the local player's character, which does not exist in menus or while loading.
bool PlayerIsInGame(const uint8_t* base) {
  const uint32_t index = LoadWord(base, 0x82A2CFC8);
  if (index > 31) {
    return false;
  }
  const uint32_t player = LoadWord(base, 0x82C51C10 + index * 4);
  return player && LoadWord(base, player + 1384);
}

}  // namespace

// Queues a cheat by its index in the game's table. Returns at once; the game thread runs it on
// its next update, or drops it if no game is in progress.
extern "C" __attribute__((used, visibility("default"))) void gtaiv_request_cheat(int cheat) {
  if (cheat >= 0 && cheat < kCheatCount) {
    pending_cheat.store(cheat, std::memory_order_relaxed);
  }
}

void MarkFrameThread(const char* role);  // game_fixes.cpp

REX_EXTERN(__imp__sub_8220E2E0);
REX_EXTERN(sub_821DA680);

// The main thread's update step, called once a frame. Cheats run here because the game's cheat
// routine expects to be on this thread, where the script engine normally calls it.
REX_HOOK_RAW(sub_8220E2E0) {
  MarkFrameThread("main");
#if defined(GTAIV_CHEAT_FILE)
  // Desktop test builds take requests from a file named in the environment.
  static int calls = 0;
  static const char* path = std::getenv("GTAIV_CHEAT_FILE");
  if (path && ++calls % 30 == 0) {
    if (std::FILE* file = std::fopen(path, "r")) {
      int cheat = -1;
      if (std::fscanf(file, "%d", &cheat) == 1) {
        gtaiv_request_cheat(cheat);
      }
      std::fclose(file);
      std::remove(path);
    }
  }
#endif
  const int cheat = pending_cheat.exchange(-1, std::memory_order_relaxed);
  if (cheat >= 0 && PlayerIsInGame(base)) {
    const PPCContext saved = ctx;
    ctx.r3.u64 = static_cast<uint32_t>(cheat);
    sub_821DA680(ctx, base);
    ctx = saved;
  }
  __imp__sub_8220E2E0(ctx, base);
}
