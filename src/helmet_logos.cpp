// Turns team logos on helmets and jersey sleeves/shoulders so they face forward, and leaves every other logo alone.
//
// Helmets put the left edge of the logo picture at the facemask on both sides, so a right-facing animal points backward
// on both sides and letters are mirrored on the player's right side.
// Jersey sleeves and shoulder tops (PLAYER and player_lo, 2-stream vertex records) have u=0 at the back and u=1 at the
// front on the player's right side (X < 0), and u=0 at the front and u=1 at the back on the player's left side (X > 0).
// So on the body:
//   right    faces forward on X < 0, backward on X > 0 -> flip X > 0 on body (both sides on helmet)
//   left     faces backward on X < 0, forward on X > 0 -> flip X < 0 on body (neither side on helmet)
//   letters  reads left-to-right on both body sides -> leave body alone (flip X < 0 on helmet)
//
// Every player owns its own body record and stream[0] (positions), while all players share stream[1] (normals, UVs,
// tangents, skin weights). So for bodies we duplicate stream[1] once per (orig_stream1_data, turn) and point players
// of that team at the shared turned stream[1] buffer + D3DVertexBuffer header, flipping pos.w on each player's own
// unshared stream[0]. That uses ~4 MB total for an entire match instead of duplicating per player.
//
// helmet_logos.txt in the APF_MODS folder says which way each logo number looks. Without the file nothing changes.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <utility>

#include <rex/kernel/heap.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

REX_EXTERN(__imp__sub_84A9DC78);  // puts a logo, a number or nothing on one material of a player
REX_EXTERN(__imp__sub_84B0F540);  // room a copy of a list of points needs
REX_EXTERN(__imp__sub_84B0F6B8);  // copies it

namespace {
enum Turn : u32 { kNone = 0, kRightSide = 1, kLeftSide = 2 };
constexpr u32 kRecord = 176, kPoints = 0x20000, kShared = 0x40000000;
constexpr u32 kPosition = 0x46E6CB71, kNormal = 0x57B6A2FA, kTangent = 0xA77313E4, kFourShorts = 0x1A215A;
constexpr u32 kMaxStreams = 4;

struct LogoRule {
  u32 helmet = kNone;
  u32 body = kNone;
};

struct StreamInfo {
  u32 ptr = 0;
  u32 stride = 0;
  u32 data = 0;
  u32 vb = 0;
  bool shared = false;
};

struct AttrInfo {
  u32 stream = 0;
  u32 offset = 0;
  bool valid = false;
};

u32 Word(u8* base, u32 a) { const u8* p = base + a; return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | p[3]; }
void Store(u8* base, u32 a, u32 v) { for (int i = 0; i < 4; ++i) base[a + i] = u8(v >> (24 - 8 * i)); }
int Short(u8* base, u32 a) { return int16_t(uint16_t(base[a] << 8 | base[a + 1])); }
void StoreShort(u8* base, u32 a, int v) { base[a] = u8(v >> 8), base[a + 1] = u8(v); }
float Real(u8* base, u32 a) { u32 v = Word(base, a); float f; std::memcpy(&f, &v, 4); return f; }

std::FILE* Notes() {
  static std::FILE* f = [] {
    const char* p = std::getenv("APF_MODS_LOG");
    return p ? std::fopen((std::string(p) + ".helmets.txt").c_str(), "w") : nullptr;
  }();
  return f;
}
template <class... A> void Note(const char* text, A... a) {
  if (std::FILE* f = Notes()) std::fprintf(f, text, a...), std::fflush(f);
}

const std::map<u32, LogoRule>& Turns() {
  static const std::map<u32, LogoRule> turns = [] {
    std::map<u32, LogoRule> out;
    const char* folder = std::getenv("APF_MODS");
    if (!folder) return out;
    std::ifstream in(std::filesystem::path(folder) / "helmet_logos.txt");
    for (std::string line; std::getline(in, line);) {
      std::istringstream words(line.substr(0, line.find('#')));
      u32 number;
      std::string way;
      if (!(words >> number >> way)) continue;
      if (way == "right") out[number] = {kRightSide | kLeftSide, kLeftSide};
      else if (way == "letters") out[number] = {kRightSide, kNone};
      else if (way == "left") out[number] = {kNone, kRightSide};
      else Note("Logo %u: \"%s\" is not right, letters or left\n", number, way.c_str());
    }
    Note("%zu logo rules loaded (helmet + body)\n", out.size());
    return out;
  }();
  return turns;
}

u32 Guest(PPCContext c, u8* base, PPCFunc* f, u32 r3, u32 r4, u32 r5 = 0, u32 r6 = 0) {
  c.r1.u64 = (c.r1.u32 - 0x200) & ~15u;
  c.r3.u64 = r3, c.r4.u64 = r4, c.r5.u64 = r5, c.r6.u64 = r6;
  f(c, base);
  return c.r3.u32;
}

u32 Copy(const PPCContext& ctx, u8* base, u32 record) {
  const u32 need = kRecord + Guest(ctx, base, __imp__sub_84B0F540, record, kPoints) + 64;
  const u32 size = (need + 0xFFF) & ~0xFFFu;
  const u32 block = rex::kernel::GetProcessRuntime()->GetGuestHeap().AllocPhysical(size, 0x1000, 3, 0, 0x1FFFFFFF, 0x1000);
  if (block) Guest(ctx, base, __imp__sub_84B0F6B8, record, block, kPoints, block + kRecord);
  return block;
}

template <class F> void EachStream(u8* base, u32 record, F f) {
  for (u32 i = 0, at = Word(base, record + 136); i < Word(base, record + 132); ++i, at += 20)
    for (u32 k = 0, s = Word(base, at + 16); k < (Word(base, at + 12) >> 16); ++k, s += 24) f(at, s);
}

bool ReadLayout(u8* base, u32 record, StreamInfo streams[kMaxStreams], u32& stream_count, u32& vert_count,
                AttrInfo attrs[3], float& add, float& mul) {
  stream_count = 0;
  vert_count = 0;
  u32 list_count = 0;
  for (u32 i = 0, at = Word(base, record + 136); i < Word(base, record + 132); ++i, at += 20) {
    ++list_count;
    vert_count = Word(base, at + 8);
    const u32 n = Word(base, at + 12) >> 16;
    for (u32 k = 0, s = Word(base, at + 16); k < n; ++k, s += 24) {
      if (stream_count >= kMaxStreams) return false;
      StreamInfo& si = streams[stream_count++];
      si.ptr = s;
      si.stride = Word(base, s + 8);
      si.data = Word(base, s + 16);
      si.vb = Word(base, s + 20);
      si.shared = (Word(base, s) & kShared) != 0;
    }
  }
  if (list_count != 1 || stream_count == 0 || !vert_count) return false;
  for (u32 k = 0; k < stream_count; ++k) {
    if (!streams[k].stride || !streams[k].data) return false;
  }
  for (int i = 0; i < 3; ++i) attrs[i] = {};
  add = 0.0f;
  mul = 0.0f;
  for (u32 i = 0, at = Word(base, record + 156); i < Word(base, record + 152); ++i, at += 64) {
    const u32 name = Word(base, at), where = Word(base, at + 8);
    const int k = name == kPosition ? 0 : name == kNormal ? 1 : name == kTangent ? 2 : -1;
    if (k < 0 || Word(base, at + 12) != kFourShorts) continue;
    const u32 sidx = (where >> 8) & 0xFF;
    const u32 soff = (where >> 16) & 0xFF;
    if (sidx >= stream_count) return false;
    attrs[k] = {sidx, soff, true};
    if (k == 0) add = Real(base, at + 16), mul = Real(base, at + 32);
  }
  return attrs[0].valid && attrs[1].valid && attrs[2].valid;
}

u32 FlipHelmetMaterial(u8* base, u32 made_record, u32 vert_count, const AttrInfo attrs[3], float add, float mul,
                       u32 material, u32 turn) {
  StreamInfo dst[kMaxStreams];
  u32 scnt = 0, vcnt = 0;
  AttrInfo da[3];
  float d_add = 0.0f, d_mul = 0.0f;
  if (!ReadLayout(base, made_record, dst, scnt, vcnt, da, d_add, d_mul) || vcnt != vert_count) return 0;
  u32 turned = 0;
  const u32 pos_d = dst[attrs[0].stream].data, pos_s = dst[attrs[0].stream].stride;
  const u32 nrm_d = dst[attrs[1].stream].data, nrm_s = dst[attrs[1].stream].stride;
  const u32 tan_d = dst[attrs[2].stream].data, tan_s = dst[attrs[2].stream].stride;
  for (u32 i = 0, part = Word(base, made_record + 128); i < Word(base, made_record + 124); ++i, part += 48) {
    if (Word(base, part + 32) != material) continue;
    const u32 from = Word(base, part + 20), much = Word(base, part + 24);
    if (from > vert_count || much > vert_count - from) return 0;
    for (u32 k = from; k < from + much; ++k) {
      const u32 p_pos = pos_d + k * pos_s + attrs[0].offset;
      const u32 p_nrm = nrm_d + k * nrm_s + attrs[1].offset;
      const u32 p_tan = tan_d + k * tan_s + attrs[2].offset;
      const float x = add + mul * float(Short(base, p_pos)) / 32767.0f;
      if (!(turn & (x < 0 ? kRightSide : kLeftSide))) continue;
      StoreShort(base, p_nrm + 6, 16384 - Short(base, p_nrm + 6));
      for (u32 a = p_tan; a < p_tan + 6; a += 2) StoreShort(base, a, -std::max(-32767, Short(base, a)));
      StoreShort(base, p_pos + 6, -std::max(-32767, Short(base, p_pos + 6)));
      ++turned;
    }
  }
  return turned;
}

u32 MakeCopy(const PPCContext& ctx, u8* base, u32 record, const char* kind_label) {
  StreamInfo orig[kMaxStreams];
  u32 scnt = 0, vcount = 0;
  AttrInfo attrs[3];
  float add = 0.0f, mul = 0.0f;
  if (!ReadLayout(base, record, orig, scnt, vcount, attrs, add, mul)) {
    Note("%s %08X has unexpected layout (streams=%u), left alone\n", kind_label, record, scnt);
    return 0;
  }
  u32 first = Copy(ctx, base, record);
  if (!first) { Note("No memory for %s %08X\n", kind_label, record); return 0; }
  bool marked = false;
  EachStream(base, first, [&](u32, u32 s) {
    const u32 v = Word(base, s);
    if (v & kShared) marked = true, Store(base, s, v & ~kShared);
  });
  u32 made = marked ? Copy(ctx, base, first) : first;
  if (!made) { Note("No memory for second copy of %s %08X\n", kind_label, record); return 0; }
  u32 idx = 0;
  bool distinct_ok = true;
  EachStream(base, made, [&](u32, u32 s) {
    if (idx < scnt) {
      if (orig[idx].shared) Store(base, s, Word(base, s) | kShared);
      const u32 d = Word(base, s + 16);
      if (!d || d == orig[idx].data) distinct_ok = false;
    }
    ++idx;
  });
  if (!distinct_ok || idx != scnt) {
    Note("%s %08X copy shares stream buffers, left alone\n", kind_label, record);
    return 0;
  }
  return made;
}

struct MadeHelmet {
  u32 list = 0;
  u32 points = 0;
  u8 start[64] = {};
  std::set<u32> flipped_mats;
};

void TurnHelmet(const PPCContext& ctx, u8* base, u32 helmet, u32 material, u32 turn, u32 lr) {
  static std::mutex lock;
  static std::map<std::pair<u32, u32>, MadeHelmet> made;
  static std::map<u32, u32> copy_to_orig;
  std::lock_guard hold(lock);
  for (u32 i = 0, model = Word(base, helmet + 64); i < Word(base, helmet + 60); ++i, model += 144) {
    u32 record = Word(base, model + 104);
    if (!record) continue;
    auto cit = copy_to_orig.find(record);
    if (cit != copy_to_orig.end()) record = cit->second;
    if (turn == kNone) {
      if (cit != copy_to_orig.end()) Store(base, model + 104, record);
      continue;
    }
    bool has = false;
    for (u32 k = 0, part = Word(base, record + 128); k < Word(base, record + 124); ++k, part += 48)
      has |= Word(base, part + 32) == material;
    if (!has) continue;
    StreamInfo orig[kMaxStreams];
    u32 scnt = 0, vcount = 0;
    AttrInfo attrs[3];
    float add = 0.0f, mul = 0.0f;
    if (!ReadLayout(base, record, orig, scnt, vcount, attrs, add, mul) || scnt != 1) continue;
    const u32 sig_points = orig[0].data;
    auto [it, fresh] = made.try_emplace({record, turn});
    MadeHelmet& m = it->second;
    if (fresh || m.points != sig_points || std::memcmp(m.start, base + sig_points, sizeof m.start)) {
      m.points = sig_points;
      std::memcpy(m.start, base + sig_points, sizeof m.start);
      m.flipped_mats.clear();
      m.list = MakeCopy(ctx, base, record, "Helmet");
      if (m.list) copy_to_orig[m.list] = record;
    }
    if (!m.list) continue;
    if (m.flipped_mats.insert(material).second) {
      const u32 turned = FlipHelmetMaterial(base, m.list, vcount, attrs, add, mul, material, turn);
      Note("Helmet %08X (lr=%08X) mat=%u turn=%u: %u of %u points turned, copy=%08X\n",
           record, lr, material, turn, turned, vcount, m.list);
    }
    Store(base, model + 104, m.list);
  }
}

struct SharedBodyS1 {
  u32 orig_s1 = 0;
  u32 s1_data = 0;
  u32 s1_vb = 0;
  u8 start[64] = {};
  std::set<u32> flipped_mats;
};

void TurnBody(const PPCContext& ctx, u8* base, u32 body, u32 material, u32 turn, u32 lr) {
  static std::mutex lock;
  static std::map<std::pair<u32, u32>, SharedBodyS1> cache;  // {orig_s1_data, turn}
  static std::map<u32, u32> s1_to_orig;                      // made_s1_data -> orig_s1_data
  static std::map<u32, u32> s1_to_vb;                        // orig_s1_data -> orig_s1_vb
  static std::map<std::pair<u32, u32>, u32> s0_mat_turn;     // {s0_data, mat} -> currently flipped turn bits
  std::lock_guard hold(lock);
  for (u32 i = 0, model = Word(base, body + 64); i < Word(base, body + 60); ++i, model += 144) {
    const u32 record = Word(base, model + 104);
    if (!record) continue;
    bool has = false;
    for (u32 k = 0, part = Word(base, record + 128); k < Word(base, record + 124); ++k, part += 48)
      has |= Word(base, part + 32) == material;
    if (!has) continue;
    StreamInfo orig[kMaxStreams];
    u32 scnt = 0, vcount = 0;
    AttrInfo attrs[3];
    float add = 0.0f, mul = 0.0f;
    if (!ReadLayout(base, record, orig, scnt, vcount, attrs, add, mul) || scnt != 2 ||
        attrs[0].stream != 0 || attrs[1].stream != 1 || attrs[2].stream != 1) {
      continue;
    }
    const u32 cur_s1 = orig[1].data;
    auto cit = s1_to_orig.find(cur_s1);
    const u32 orig_s1 = (cit != s1_to_orig.end()) ? cit->second : cur_s1;
    if (cit == s1_to_orig.end()) s1_to_vb[orig_s1] = orig[1].vb;

    // Flip/unflip pos.w on this player's own unshared stream[0] only for changed side bits
    const u32 s0_data = orig[0].data;
    if (!orig[0].shared) {
      u32& cur_bits = s0_mat_turn[{s0_data, material}];
      const u32 diff_bits = cur_bits ^ turn;
      if (diff_bits) {
        for (u32 p_i = 0, part = Word(base, record + 128); p_i < Word(base, record + 124); ++p_i, part += 48) {
          if (Word(base, part + 32) != material) continue;
          const u32 from = Word(base, part + 20), much = Word(base, part + 24);
          if (from > vcount || much > vcount - from) break;
          for (u32 k = from; k < from + much; ++k) {
            const u32 p_pos = s0_data + k * orig[0].stride + attrs[0].offset;
            const float x = add + mul * float(Short(base, p_pos)) / 32767.0f;
            if (diff_bits & (x < 0 ? kRightSide : kLeftSide))
              StoreShort(base, p_pos + 6, -std::max(-32767, Short(base, p_pos + 6)));
          }
        }
        cur_bits = turn;
      }
    }

    if (turn == kNone) {
      if (cur_s1 != orig_s1) {
        Store(base, orig[1].ptr + 16, orig_s1);
        Store(base, orig[1].ptr + 20, s1_to_vb[orig_s1]);
      }
      continue;
    }

    auto [it, fresh] = cache.try_emplace({orig_s1, turn});
    SharedBodyS1& m = it->second;
    if (fresh || m.orig_s1 != orig_s1 || std::memcmp(m.start, base + orig_s1, sizeof m.start)) {
      m.orig_s1 = orig_s1;
      std::memcpy(m.start, base + orig_s1, sizeof m.start);
      m.flipped_mats.clear();
      // Temporarily clear kShared on stream[1] AND mark stream[0] shared so Copy() ONLY allocates stream[1] + its VB header!
      const u32 f0 = Word(base, orig[0].ptr), f1 = Word(base, orig[1].ptr);
      const u32 saved_d1 = orig[1].data, saved_vb1 = orig[1].vb;
      Store(base, orig[0].ptr, f0 | kShared);
      Store(base, orig[1].ptr, f1 & ~kShared);
      Store(base, orig[1].ptr + 16, orig_s1);
      Store(base, orig[1].ptr + 20, s1_to_vb[orig_s1]);
      const u32 made_rec = Copy(ctx, base, record);
      Store(base, orig[0].ptr, f0);
      Store(base, orig[1].ptr, f1);
      Store(base, orig[1].ptr + 16, saved_d1);
      Store(base, orig[1].ptr + 20, saved_vb1);
      if (!made_rec) {
        Note("No memory for shared Body stream[1] orig=%08X turn=%u verts=%u\n", orig_s1, turn, vcount);
        continue;
      }
      StreamInfo dst[kMaxStreams];
      u32 dst_scnt = 0, dst_vcnt = 0;
      AttrInfo da[3];
      float d_add = 0.0f, d_mul = 0.0f;
      if (!ReadLayout(base, made_rec, dst, dst_scnt, dst_vcnt, da, d_add, d_mul) || dst_scnt != 2 ||
          !dst[1].data || dst[1].data == orig_s1) {
        Note("Shared Body stream[1] copy invalid orig=%08X turn=%u\n", orig_s1, turn);
        continue;
      }
      m.s1_data = dst[1].data;
      m.s1_vb = dst[1].vb;
      s1_to_orig[m.s1_data] = orig_s1;
      Note("Body shared stream[1] created orig=%08X -> copy=%08X vb=%08X (verts=%u, turn=%u)\n",
           orig_s1, m.s1_data, m.s1_vb, vcount, turn);
    }
    if (!m.s1_data) continue;
    if (m.flipped_mats.insert(material).second) {
      u32 turned = 0;
      for (u32 p_i = 0, part = Word(base, record + 128); p_i < Word(base, record + 124); ++p_i, part += 48) {
        if (Word(base, part + 32) != material) continue;
        const u32 from = Word(base, part + 20), much = Word(base, part + 24);
        if (from > vcount || much > vcount - from) { turned = 0; break; }
        for (u32 k = from; k < from + much; ++k) {
          const u32 p_pos = s0_data + k * orig[0].stride + attrs[0].offset;
          const u32 p_nrm = m.s1_data + k * orig[1].stride + attrs[1].offset;
          const u32 p_tan = m.s1_data + k * orig[1].stride + attrs[2].offset;
          const float x = add + mul * float(Short(base, p_pos)) / 32767.0f;
          if (!(turn & (x < 0 ? kRightSide : kLeftSide))) continue;
          StoreShort(base, p_nrm + 6, 16384 - Short(base, p_nrm + 6));
          for (u32 a = p_tan; a < p_tan + 6; a += 2) StoreShort(base, a, -std::max(-32767, Short(base, a)));
          ++turned;
        }
      }
      Note("Body (lr=%08X) mat=%u orig_s1=%08X turn=%u: %u of %u points turned -> shared_s1=%08X\n",
           lr, material, orig_s1, turn, turned, vcount, m.s1_data);
    }
    Store(base, orig[1].ptr + 16, m.s1_data);
    Store(base, orig[1].ptr + 20, m.s1_vb);
  }
}

u32 FindOwnerObject(u8* base, u32 player, u32 mat_ptr, const u32 offsets[], size_t count, u32& out_mat_idx) {
  for (size_t i = 0; i < count; ++i) {
    const u32 obj = Word(base, player + offsets[i]);
    if (!obj) continue;
    const u32 materials = Word(base, obj + 56);
    if (!materials || mat_ptr < materials) continue;
    const u32 at = mat_ptr - materials;
    if (at % 40 == 0 && at / 40 < Word(base, obj + 48)) {
      out_mat_idx = at / 40;
      return obj;
    }
  }
  return 0;
}
}  // namespace

REX_EXTERN(sub_84A9DC78);
REX_HOOK_RAW(sub_84A9DC78) {  // r3 player, r5 material, r6 what to show (1 is the logo), r8 the team's uniform
  constexpr u32 kFromHelmet = 0x84A9E204;
  constexpr u32 kFromBody0 = 0x84A9EED8;  // b5[0]: top of shoulder
  constexpr u32 kFromBody1 = 0x84A9EEA4;  // b5[1]: outer sleeve
  constexpr u32 kFromBody2 = 0x84A9EE70;  // b5[2]: collar/waist patch (log only)
  const PPCContext before = ctx;
  __imp__sub_84A9DC78(ctx, base);
  if (before.r6.u32 != 1 || Turns().empty()) return;
  const u32 lr = u32(before.lr);
  const bool is_helmet = lr == kFromHelmet;
  const bool is_body = lr == kFromBody0 || lr == kFromBody1 || lr == kFromBody2;
  if (!is_helmet && !is_body) return;
  const u32 player = before.r3.u32;
  const u32 logo = base[Word(base, before.r8.u32 + 20)];
  const auto it = Turns().find(logo);
  if (it == Turns().end()) return;
  if (is_helmet) {
    const u32 helmet = Word(base, player + 116);
    if (!helmet) return;
    const u32 materials = Word(base, helmet + 56);
    if (!materials || before.r5.u32 < materials) return;
    const u32 at = before.r5.u32 - materials;
    if (at % 40 || at / 40 >= Word(base, helmet + 48)) return;
    TurnHelmet(before, base, helmet, at / 40, it->second.helmet, lr);
    return;
  }
  static constexpr u32 kBodyOffsets[3] = {104, 108, 112};
  u32 mat_idx = 0;
  const u32 body = FindOwnerObject(base, player, before.r5.u32, kBodyOffsets, 3, mat_idx);
  if (!body) return;
  if (lr == kFromBody2) {
    static std::mutex log_lock;
    static std::set<std::pair<u32, u32>> seen;
    std::lock_guard hold(log_lock);
    if (seen.insert({mat_idx, logo}).second)
      Note("Body2 skipped (b5[2]) lr=%08X mat=%u logo=%u\n", lr, mat_idx, logo);
    return;
  }
  TurnBody(before, base, body, mat_idx, it->second.body, lr);
}
