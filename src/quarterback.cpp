// Smarter CPU quarterbacks, for passes only. The user's own quarterback never gets here.
//
// The game's own version (84822270, once per frame after the snap) looks at all five receivers at once and throws when
// one is open enough. For throws, his Read Coverage rating matters only under pressure. This file changes one step, 8481DBF8, which
// picks the best receiver:
//   1. He goes through his receivers in the play's own order (the game already sorts them: its first, second and third read,
//      then the rest). Good ones have looked at up to three by the time they start, and get through the rest faster.
//   2. He can misjudge how open a man is. Bad ones misjudge more.
//   3. With time and no pressure, a good one waits a moment for a man who is really open instead of taking the first
//      short throw.
// The game still decides how open "open enough" is, how pressure works, and how good the throw is.
//
// APF_SMART_QB=0 turns it off. APF_QB_LOG names a file for test notes, and APF_QB_SKILL (0 to 1) makes every CPU
// quarterback that good, for tests.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

#define GAME(f) REX_EXTERN(sub_##f); REX_EXTERN(__imp__sub_##f)
GAME(84822270); GAME(84823328); GAME(8481DBF8); GAME(847CCC28); GAME(84ADB258);

namespace {
constexpr u32 kBrain = 0x85158530;     // +0 pressure, +88 when he took the snap, +96 quick pass (a drop under 4 yards), +168 receivers
constexpr u32 kReceivers = kBrain + 192;  // 192 bytes each: +0 player, +8 spots, +20 can be thrown to, +32 spots
constexpr u32 kClock = 0x84F0A160;
// A spot is 32 bytes. +20 is how open he will be there, up to about 1.

u32 passer = 0, play = 0, frames = 0;
float skill = 0;  // 0 worst, 1 best. Starters read about 0.70 to 0.95 in play, so that is the range used

u32 Word(u8* base, u32 a) {
  const u8* p = base + a;
  return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | p[3];
}
void Store(u8* base, u32 a, u32 v) {
  for (int i = 0; i < 4; ++i) base[a + i] = u8(v >> (24 - 8 * i));
}
float Float(u8* base, u32 a) {
  u32 v = Word(base, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
void StoreFloat(u8* base, u32 a, float f) {
  u32 v;
  std::memcpy(&v, &f, 4);
  Store(base, a, v);
}

bool On() {
  static const char* s = std::getenv("APF_SMART_QB");
  return !s || *s != '0';
}
std::FILE* Notes() {
  static const char* path = std::getenv("APF_QB_LOG");
  static std::FILE* f = path ? std::fopen(path, "w") : nullptr;
  return f;
}

float Rating(PPCContext& ctx, u8* base, u32 man, u32 which) {  // as the game reads it in play, 0 to 1
  PPCContext c = ctx;
  c.r3.u64 = Word(base, man + 68);
  c.r4.u64 = which;
  c.r5.u64 = 8;
  sub_847CCC28(c, base);
  return float(c.f1.f64);
}

float Misjudge(u32 receiver, u32 moment) {  // -1 to 1, the same for one man for a moment, so he does not flicker
  u32 h = play * 0x9E3779B1u ^ receiver * 0x85EBCA77u ^ moment * 0xC2B2AE3Du;
  h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12;
  return float(h & 0xFFFF) / 32767.5f - 1;
}
}  // namespace

REX_HOOK_RAW(sub_84823328) {  // the quarterback starts to look for a receiver
  passer = ctx.r3.u32, ++play, frames = 0;
  if (std::FILE* f = Notes()) {  // his numbers so far
    static bool listed = false;
    u32 roster = Word(base, 0x8505D78C + 8), n = Word(base, roster), table = Word(base, roster + 4);
    for (u32 i = 0; !listed && n <= 5000 && i < n; ++i) {
      u32 p = table + 332 * i;
      if (base[p + 52] == 0 && base[p + 54] & 4) std::fprintf(f, "QB %08X read %u calm %u accuracy %u\n", p, base[p + 201], base[p + 213], base[p + 200]);
    }
    listed = true;
    std::fprintf(f, "PASSER %08X:", Word(base, passer + 68));
    for (u32 scope = 0; scope < 8; ++scope)
      for (u32 k = 0; k < 102; ++k) {
        PPCContext c = ctx;
        c.r3.u64 = Word(base, passer + 68), c.r4.u64 = k, c.r5.u64 = scope;
        sub_84ADB258(c, base);
        if (c.f1.f64 != 0) std::fprintf(f, " %u.%u=%g", scope, k, c.f1.f64);
      }
    std::fputc('\n', f);
    std::fflush(f);
  }
  __imp__sub_84823328(ctx, base);
}

REX_HOOK_RAW(sub_84822270) {  // one frame of a CPU quarterback's thinking
  u32 man = ctx.r3.u32, act = Word(base, man + 16);
  float read = Rating(ctx, base, man, 13), calm = Rating(ctx, base, man, 21);
  passer = man, ++frames;
  static const char* forced = std::getenv("APF_QB_SKILL");
  skill = forced ? float(std::atof(forced)) : std::clamp((.7f * read + .3f * calm - .68f) / .27f, 0.f, 1.f);
  __imp__sub_84822270(ctx, base);
  std::FILE* f = Notes();
  if (!f) return;
  static u32 noted = 0;
  u32 button = Word(base, act + 28);
  if (button < 66 || button > 70 || noted == play) return;
  noted = play;
  u32 aim = Word(base, Word(base, Word(base, man + 40) + 1744) + 64), n = 0;
  while (n < 5 && Word(base, kReceivers + 192 * n) != aim) ++n;
  float open = 0;
  for (u32 i = 0; n < 5 && i < std::min(Word(base, kReceivers + 192 * n + 8), 5u); ++i) open = std::max(open, Float(base, kReceivers + 192 * n + 52 + 32 * i));
  std::fprintf(f, "THROW play %u passer %08X read %.2f calm %.2f skill %.2f after %.2f to %u of %u open %.3f pressure %.2f quick %u frames %u\n", play, Word(base, man + 68), read, calm, skill,
               Float(base, kClock) - Float(base, kBrain + 88), n + 1, Word(base, kBrain + 168), open, Float(base, kBrain), Word(base, kBrain + 96), frames);
  std::fflush(f);
}

REX_HOOK_RAW(sub_8481DBF8) {  // pick the best receiver
  u32 count = std::min(Word(base, kBrain + 168), 5u);
  float since = Float(base, kClock) - Float(base, kBrain + 88);
  if (std::FILE* f = Notes()) {
    static u32 frame = 0;
    if (++frame % 15 == 0) {
      std::fprintf(f, "look play %u at %.2f bar %.2f pressure %.2f:", play, since, ctx.f1.f64, Float(base, kBrain));
      for (u32 i = 0; i < count; ++i) {
        u32 r = kReceivers + 192 * i;
        std::fprintf(f, " %u%s", i + 1, Word(base, r + 20) ? "" : "x");
        for (u32 k = 0; k < std::min(Word(base, r + 8), 5u); ++k) std::fprintf(f, "/%.2f", Float(base, r + 52 + 32 * k));
      }
      std::fputc('\n', f);
    }
  }
  if (!On() || !passer) return __imp__sub_8481DBF8(ctx, base);
  float each = (.75f - .45f * skill) * (Word(base, kBrain + 96) ? .6f : 1.f), wrong = .10f * (1 - skill);
  u32 seen = 1 + u32(2 * skill + std::max(since, 0.f) / each), moment = u32(std::max(since, 0.f) / .5f);
  u32 can[5], open[5][5];
  for (u32 i = 0; i < count; ++i) {
    u32 r = kReceivers + 192 * i;
    can[i] = Word(base, r + 20);
    if (i >= seen) Store(base, r + 20, 0);
    for (u32 k = 0; k < 5; ++k) {
      open[i][k] = Word(base, r + 52 + 32 * k);
      StoreFloat(base, r + 52 + 32 * k, Float(base, r + 52 + 32 * k) + wrong * Misjudge(i, moment));
    }
  }
  if (Float(base, kBrain) < .3f) ctx.f1.f64 += .12f * skill * std::clamp(1 - since, 0.f, 1.f);
  __imp__sub_8481DBF8(ctx, base);
  for (u32 i = 0; i < count; ++i) {
    u32 r = kReceivers + 192 * i;
    Store(base, r + 20, can[i]);
    for (u32 k = 0; k < 5; ++k) Store(base, r + 52 + 32 * k, open[i][k]);
  }
}
