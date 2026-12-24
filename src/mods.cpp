// Loads changed game files from a folder, so the disc copy never has to change.
//
// APF_MODS names the folder. A file in it replaces the disc file with the same name, such as global.iff or
// player_head_id_7600.iff. A disc file whose name is not known goes by its number, such as 10EF4DCC.iff.
// Everything the game reads from its big archive goes through 84B91B00, so this answers there for replaced files.
// APF_MODS_LOG names a file for notes.

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <rex/kernel/heap.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

#define GAME(f) REX_EXTERN(sub_##f); REX_EXTERN(__imp__sub_##f)
GAME(84B91578); GAME(84B91B00); GAME(84B18740); GAME(84B1A528); GAME(84B16398); GAME(846774D8);

namespace {
struct File { std::string name; std::vector<u8> data; bool used = false; };
std::map<u32, File> files;  // by the checksum the archive uses. Filled once, before anything is read

u32 Word(u8* base, u32 a) {
  const u8* p = base + a;
  return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | p[3];
}
void Store(u8* base, u32 a, u32 v) {
  for (int i = 0; i < 4; ++i) base[a + i] = u8(v >> (24 - 8 * i));
}
std::FILE* Notes() {
  static const char* path = std::getenv("APF_MODS_LOG");
  static std::FILE* f = path ? std::fopen(path, "w") : nullptr;
  return f;
}
template <class... A> void Note(const char* text, A... a) {
  if (std::FILE* f = Notes()) std::fprintf(f, text, a...), std::fflush(f);
}

u32 Number(const std::string& name) {  // CRC-32 of the name in capitals, or the number itself
  std::string stem = name.substr(0, name.find('.'));
  if (stem.size() == 8 && std::all_of(stem.begin(), stem.end(), [](unsigned char c) { return std::isxdigit(c); })) return u32(std::stoul(stem, nullptr, 16));
  u32 c = ~0u;
  for (unsigned char ch : name) {
    c ^= u32(std::toupper(ch));
    for (int k = 0; k < 8; ++k) c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0);
  }
  return ~c;
}
}  // namespace

REX_HOOK_RAW(sub_84B91578) {  // open the archive and read its list of files
  u32 archive = ctx.r3.u32;
  __imp__sub_84B91578(ctx, base);
  static const char* folder = std::getenv("APF_MODS");
  if (!ctx.r3.u32 || !folder || !files.empty()) return;
  Note("Changed files come from %s\n", folder);  // also clears the notes of the last game
  u32 list = Word(base, archive + 544), sector = Word(base, list + 4), count = Word(base, list + 16), first = Word(base, list + 20);
  std::error_code bad;
  for (std::filesystem::directory_iterator it(folder, bad), end; !bad && it != end; it.increment(bad)) {
    const auto& e = *it;
    std::error_code skip;
    if (!e.is_regular_file(skip)) continue;
    std::string name;
    for (wchar_t c : e.path().filename().wstring()) name += c < 128 ? char(c) : '?';  // disc names are plain letters
    std::string kind = name.size() > 4 ? name.substr(name.size() - 4) : "";
    for (char& c : kind) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (kind != ".iff" && kind != ".cdf") { Note("NOT AN .IFF/.CDF FILE %s\n", name.c_str()); continue; }
    u32 number = Number(name), at = 0;
    for (u32 i = 0; i < count && !at; ++i)
      if (Word(base, first + 12 * i) == number) at = first + 12 * i;
    if (!at) { Note("NOT ON THE DISC %s\n", name.c_str()); continue; }
    std::ifstream in(e.path(), std::ios::binary);
    const auto size = std::filesystem::file_size(e.path(), skip);
    std::vector<u8> data(skip ? 0 : std::size_t(size));  // read in one go. Byte by byte was four times slower
    if (skip || !in.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size()))) { Note("COULD NOT READ %s\n", name.c_str()); continue; }
    const u32 magic = data.size() >= 4 ? Word(data.data(), 0) : 0;
    const bool is_iff = (magic == 0xFF3BEF94u);
    const bool is_lc  = (magic == 0xF0985030u);
    const bool is_cdf = (magic == 0x0E4837C3u);
    if (!is_iff && !is_lc && !is_cdf) { Note("NOT A GAME FILE %s\n", name.c_str()); continue; }
    if ((is_iff || is_lc) && (data.size() < 12 || Word(data.data(), 8) > data.size())) { Note("CUT OFF %s\n", name.c_str()); continue; }  // the file says how long it is
    if (is_cdf && (data.size() < 20 || Word(data.data(), 8) > data.size())) { Note("CUT OFF %s\n", name.c_str()); continue; }
    data.resize((data.size() + sector - 1) / sector * sector);
    Note("REPLACED %s, %u sectors instead of %u\n", name.c_str(), u32(data.size() / sector), Word(base, at + 8));
    Store(base, at + 8, u32(data.size() / sector));  // each entry is number, first sector, sectors
    files[number] = {name, std::move(data)};
  }
  if (files.empty()) Note("Nothing was replaced\n");
}

REX_HOOK_RAW(sub_84B91B00) {  // read: r5 is the file's entry, r6 where to put it, r7 the place in the file, r8 how much
  auto it = files.empty() ? files.end() : files.find(Word(base, ctx.r5.u32));
  if (it == files.end()) return __imp__sub_84B91B00(ctx, base);
  File& f = it->second;
  u64 place = ctx.r7.u64, much = ctx.r8.u32;
  if (!f.used) f.used = true, Note("READ %s\n", f.name.c_str());
  if (!much || place > f.data.size() || much > f.data.size() - place) return __imp__sub_84B91B00(ctx, base);  // the game reports the mistake itself
  std::memcpy(base + ctx.r6.u32, f.data.data() + place, much);
  ctx.r3.u64 = much;
}

// Every player on the field gets an own copy of the head, because faces move. The game measures its common head once and gives
// each player a slot of that size, then copies a star's own head into it without looking. A finer star head ran into the next
// slot and was not drawn. So this measures the star's head and gives that player a block of its own when the slot is too small.
REX_HOOK_RAW(sub_84B1A528) {  // copy: r3 the model file, r4 what to copy, r5 where to, r6 and r7 a function that picks and its value
  constexpr u32 kSlotSizes = 0x8522D5A0, kHead = 2;  // the sizes of the four slots. The third is the head
  if (files.empty() || u32(ctx.lr) != 0x84AA2C04 || ctx.r30.u32 != kHead) return __imp__sub_84B1A528(ctx, base);
  const PPCContext before = ctx;
  const u32 out = (before.r1.u32 - 0x100) & ~15u;
  ctx.r1.u64 = out - 0x100;  // below the caller's stack, with room for the two answers
  ctx.r5.u64 = out, ctx.r6.u64 = out + 4, ctx.r7.u64 = before.r6.u64, ctx.r8.u64 = before.r7.u64;
  __imp__sub_84B18740(ctx, base);
  const u32 need = Word(base, out), room = Word(base, kSlotSizes + 4 * kHead);
  ctx = before;
  if (need > room) {
    static std::mutex lock;
    static std::map<u32, std::pair<u32, u32>> own;  // slot -> block and its size, kept for the next star in that slot
    std::lock_guard hold(lock);
    auto& [block, size] = own[before.r5.u32];
    if (size < need) {
      size = (need + 0xFFFF) & ~0xFFFFu;
      block = rex::kernel::GetProcessRuntime()->GetGuestHeap().AllocPhysical(size, 0x10000, 3, 0, 0x1FFFFFFF, 0x10000);
      Note("OWN BLOCK for a head of %u bytes, the slot has %u%s\n", need, room, block ? "" : ", but there is no memory");
      if (!block) size = 0;
    }
    if (block) ctx.r5.u64 = block;
  }
  __imp__sub_84B1A528(ctx, base);
}

// The game's start uses a shared item of global.iff without checking that it is there. Another thread adds a loaded file
// to the list a moment after it is read, so now and then the item is not there yet and the game crashes. Wait for it.
REX_HOOK_RAW(sub_846774D8) {
  auto there = [&] {
    PPCContext c = ctx;  // the same question the game asks next
    c.r3.u64 = 0x852B70C4; c.r4.u64 = 0xBB05A9C1; c.r5.u64 = 0; c.r6.u64 = 0x71A5E136; c.r7.u64 = Word(base, 0x820043DC);
    c.r8.u64 = c.r9.u64 = c.r10.u64 = 0;
    __imp__sub_84B16398(c, base);
    return c.r3.u32 != 0;
  };
  if (!Word(base, 0x84F335D0) && !there()) {  // the word is set once the game has its item
    int waited = 0;
    do { std::this_thread::sleep_for(std::chrono::milliseconds(1)); } while (!there() && ++waited < 10000);
    Note("%s\n", waited < 10000 ? "WAITED for global.iff" : "GAVE UP waiting for global.iff");
  }
  __imp__sub_846774D8(ctx, base);
}
