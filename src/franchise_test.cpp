// Test copy only. Starts the game's unused Franchise code and logs league years, up to ten years.
//
// It runs only when APF_FRANCHISE_LOG names a log file. Once the teams are loaded it calls, in
// one frame of the main thread: NewFranchise (849DED08), marks team 0 as the user's, then
// SetupLeagueMode (849DF2F0), then the game's own "play up to this date" function (849F93B8) once
// per date. While it runs, dialogs, progress messages and menu changes are logged and skipped.
//
// If APF_FRANCHISE_SCREEN is also set, it stops after a few weeks and opens an old Franchise screen instead:
//   show     the SportsCenter style weekly show (84B00948)
//   week     the weekly schedule, FranchiseMenu_Weekly (820E1908)
//
// With APF_FRANCHISE set instead, nothing runs by itself: the main menu gets a Franchise button that lets you
// pick a team and opens a Franchise desk. APF_FRANCHISE_LOG is then only where the notes go.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <map>

#include <rex/chrono.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

#define GAME(f) REX_EXTERN(sub_##f); REX_EXTERN(__imp__sub_##f)
GAME(84691268); GAME(846E5408); GAME(8475EA00); GAME(846F8A60); GAME(846F8B80); GAME(8467FA58);
GAME(849DED08); GAME(849DF2F0); GAME(849F93B8); GAME(8467D830); GAME(8467D658); GAME(8474D980);
GAME(8467FBD0); GAME(849DDA88); GAME(849DDB18); GAME(849EDC20); GAME(849DDE78);
GAME(849DE350); GAME(847516A8); GAME(8467F760); GAME(849F39C0); GAME(849F5068); GAME(849EDA18); GAME(849FA2D8); GAME(849FA340); GAME(849E3AB0); GAME(849F3740); GAME(849E8B68); GAME(84969D58); GAME(849E5998); GAME(849E58F8); GAME(847469D8); GAME(84AA7710); GAME(849EA1E8); GAME(849E4F20); GAME(849E9C90); GAME(849DEA78);
GAME(84B00948); GAME(84B008D8); GAME(84B00588); GAME(84AEE800); GAME(84B13888); GAME(8496A998); GAME(849FA760); GAME(84A1FD00); GAME(84A21978); GAME(84A21838); GAME(84A21740); GAME(84A21C00); GAME(846E5AD8); GAME(849DEAE8); GAME(849F9388); GAME(84751BC0); GAME(84A21D48); GAME(849FA740); GAME(849F4988); GAME(849DE568);
GAME(846F45E0); GAME(846F5798); GAME(846F5518); GAME(846F5508); GAME(846F89C8); GAME(846E5978); GAME(846E59E8); GAME(84A1FE68); GAME(84A54C80); GAME(849DEFD8); GAME(84AE8948); GAME(84AE8C40); GAME(84AE8F50); GAME(849F7498); GAME(84A561F8); GAME(846F9018); GAME(8467D6B8);

namespace {
const char* screen = nullptr;  // the old screen to open, if any
bool showing = false;
bool league = false;  // a Franchise is in progress, so the fixes below apply. 'running' also skips menus and dialogs
bool fired = false, year_end = false, running = false, finished = false;
int games = 0;
std::FILE* out = nullptr;
std::chrono::steady_clock::time_point began;

u32 Word(u8* base, u32 a) {
  const u8* p = base + a;
  return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | p[3];
}
void Store(u8* base, u32 a, u32 v) {
  for (int i = 0; i < 4; ++i) base[a + i] = u8(v >> (24 - 8 * i));
}
u32 Half(u8* base, u32 a) { return Word(base, a) >> 16; }

std::string Text(u8* base, u32 a) {  // the game's text is 16-bit, high byte first
  std::string s;
  if (a < 0x40000000) return "(none)";
  for (int i = 0; i < 300; ++i, a += 2) {
    u32 c = Half(base, a);
    if (!c) break;
    s += c >= 32 && c < 127 ? char(c) : ' ';
  }
  return s;
}

std::string Date(u32 d) {
  char s[48];
  std::snprintf(s, sizeof s, "%u-%02u-%02u(%08X)", 2000 + (d >> 25), (d >> 21 & 15) + 1, d >> 16 & 31, d);
  return d ? s : "none";
}

template <typename... A>
void Log(const char* f, A... a) {
  if (!out) return;
  std::fprintf(out, "%8.3f ", std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
  std::fprintf(out, f, a...);
  std::fputc('\n', out);
  std::fflush(out);
  static int lines = 0;
  if (++lines > 20000) std::_Exit(3);  // something is repeating
}

u32 Call(PPCFunc* f, PPCContext& ctx, u8* base, u32 a = 0, u32 b = 0) {
  ctx.r3.u64 = a;
  ctx.r4.u64 = b;
  ctx.r5.u64 = 0;
  f(ctx, base);
  return ctx.r3.u32;
}

constexpr u32 kState = 0x84F38418, kSettings = 0x84F3F8F8, kLeague = 0x851D1910, kEvents = 0x84F3E8A0;

void State(PPCContext& ctx, u8* base, const char* when) {
  Log("%s: mode %u phase %u teams %u date %s year %u switch %u, first-phase setting %u, cap %u, %u events", when,
      Word(base, kState), Word(base, kState + 4), Word(base, kState + 8), Date(Word(base, kState + 12)).c_str(),
      Word(base, kState + 20), Word(base, kSettings + 560), Word(base, kSettings + 516),
      Word(base, kLeague + 556), Word(base, kEvents));
}

void Teams(PPCContext& ctx, u8* base) {
  std::string s;
  u32 n = Word(base, kState + 8);
  for (u32 i = 0; i < n && i < 40; ++i) {
    u32 t = Call(sub_8467D658, ctx, base, i);
    s += t ? " " + std::to_string(base[t + 197]) + "/" + std::to_string(Word(base, t + 204)) : " none";
  }
  Log("players/payroll by team:%s", s.c_str());
}

// The roster: {players, player table, templates, template table, lists, list table}. Byte 54 of a player
// holds flags: 4 slot in use, 8 leaving, 16 rookie not yet in the league. List 0 is the free agents.
void Players(u8* base) {
  u32 roster = Word(base, 0x8505D78C + 8), n = Word(base, roster), table = Word(base, roster + 4), used = 0, leaving = 0, rookies = 0;
  if (n > 5000) return Log("player table not found");
  for (u32 i = 0; i < n; ++i) {
    u8 f = base[table + 332 * i + 54];
    used += f >> 2 & 1; leaving += f >> 3 & 1; rookies += (f & 20) == 20;
  }
  Log("players: %u slots, %u used, %u leaving, %u rookies waiting, %u free agents, %u templates, %u free stat lines", n, used, leaving,
      rookies, Word(base, Word(base, roster + 20)), Word(base, roster + 8), Word(base, 0x85235B10 + 24000));
}

void Schedule(u8* base, int before, int after) {
  u32 table = Word(base, 0x851D18FC), n = Word(base, 0x851D1904), at = Word(base, 0x851D190C);
  Log("schedule: %u games, next is %u", n, at);
  for (int i = int(at) - before; i < int(at) + after; ++i) {
    if (i < 0 || i >= int(n)) continue;
    u32 g = table + 24 * i;
    Log("  game %d: status %u, teams %d at %d, %s", i, base[g], i16(Half(base, g + 2)), i16(Half(base, g + 4)),
        Date(Word(base, g + 16)).c_str());
  }
}

// The game looks games up by date with a binary search, but the shipped schedule has an entry out of
// order. Puts the dated games in order and leaves undated ones where they are, at the end.
void SortSchedule(u8* base) {
  u32 table = Word(base, 0x851D18FC), n = Word(base, 0x851D1904), moved = 0;
  if (!table || n > 400) return Log("    schedule not found");
  std::vector<std::array<u8, 24>> v(n);
  std::memcpy(v.data(), base + table, 24 * n);
  auto date = [](const std::array<u8, 24>& g) { return u32(g[16]) << 24 | g[17] << 16 | g[18] << 8 | g[19]; };
  std::stable_sort(v.begin(), v.end(), [&](auto& a, auto& b) { return (date(a) ? date(a) : ~0u) < (date(b) ? date(b) : ~0u); });
  for (u32 i = 0; i < n; ++i) moved += std::memcmp(v[i].data(), base + table + 24 * i, 24) != 0;
  std::memcpy(base + table, v.data(), 24 * n);
  Log("    sorted %u games, %u moved", n, moved);
}

bool Begin(PPCContext& ctx, u8* base, u32 index) {  // start a league with this team as the user's
  u32 menu = Word(base, 0x84FEF500);
  Log("menu %08X", menu);
  State(ctx, base, "before");
  league = true;
  // The game's own settings: 524 scales salaries to fit the cap. Season mode turns on the others,
  // and 536 and 544 let the computer manage the user's roster.
  for (u32 at : {524, 532, 536, 540, 544, 548}) Store(base, kSettings + at, 1);
  Log("NewFranchise returned %u", Call(sub_849DED08, ctx, base));
  State(ctx, base, "after NewFranchise");
  Teams(ctx, base);
  u32 team = Call(sub_8467D658, ctx, base, index);
  if (!team) return Log("STOP: no team %u", index), false;
  Call(sub_8467D830, ctx, base, team, 1);
  Call(sub_849F7498, ctx, base, team);  // Season's screens keep their own note of the user's team
  Log("SetupLeagueMode returned %u", Call(sub_849DF2F0, ctx, base, menu));
  State(ctx, base, "after SetupLeagueMode");
  for (u32 i = 0, n = Word(base, kEvents); i < n && i < 100; ++i)
    Log("  event %2u type %2u on %s", i, Word(base, kEvents + 12 + 20 * i), Date(Word(base, kEvents + 8 + 20 * i)).c_str());
  return true;
}

u32 job = 0;  // the team the user coaches
u32 kicks = 0;  // tacklers picked with the corrected range
bool copied = false;  // the players that rookies are made from
bool play = false;      // stop at the user's next game and play it
bool launched = false;  // that game is starting

u32 stuck = 0;
bool fail_start = false;  // for a test: treat the next new league as failed
bool Step(PPCContext& ctx, u8* base) {  // play up to the next date on the calendar or the schedule
  static u32 phase = 99, steps = 0;
  u32 menu = Word(base, 0x84FEF500), e = Call(sub_8467FBD0, ctx, base), g = Call(sub_849DDA88, ctx, base);
  u32 next = !e ? g : !g ? e : e < g ? e : g;
  ++steps;
  if (!next) return State(ctx, base, "STOP: calendar is empty"), false;
  Call(sub_849F93B8, ctx, base, next, menu);
  if (Word(base, kState + 4) != phase) {
    phase = Word(base, kState + 4);
    Log("step %u, %d games simulated so far", steps, games);
    State(ctx, base, "  new phase");
    Teams(ctx, base);
    Players(base);
  }
  if (fired) {  // no menu to pick a new team, so take the next one
    static u32 times = 0;
    fired = false;
    if (++times >= Word(base, kState + 8)) return Log("STOP: fired by every team"), false;
    job = (job + 1) % Word(base, kState + 8);
    Call(sub_8467D830, ctx, base, Call(sub_8467D658, ctx, base, job), 1);
    Call(sub_849F7498, ctx, base, Call(sub_8467D658, ctx, base, job));
    Log("    FIRED in year %u: the user now coaches team %u", Word(base, kState + 20), job);
    return true;
  }
  u32 e2 = Call(sub_8467FBD0, ctx, base), g2 = Call(sub_849DDA88, ctx, base);
  stuck = e2 == e && g2 == g ? stuck + 1 : 0;
  if (stuck == 2) {
    Log("next event %s, next game %s, current date %s", Date(e).c_str(), Date(g).c_str(), Date(Word(base, kState + 12)).c_str());
    Schedule(base, 14, 20);
    return Log("STOP: no progress"), false;
  }
  return true;
}

void Run(PPCContext& ctx, u8* base) {
  if (!Begin(ctx, base, 0)) return;
  for (int step = 1; step <= 3000; ++step) {
    if (!Step(ctx, base)) return;
    u32 phase = Word(base, kState + 4);
    if (screen && phase == 8 && games >= 48 && i32(Call(sub_84B008D8, ctx, base)) >= 3) {
      Log("ready for the screen, last full week %d", i32(Call(sub_84B008D8, ctx, base)));
      return State(ctx, base, "league");
    }
    if (Word(base, kState + 20) == 10 && phase == 8) return Log("DONE: ten years finished");
  }
  Log("STOP: step limit");
}

constexpr u32 kShow = 0x852B4FA0;  // up to 512 {segment, value} pairs, then the count, the current one and flags

// The weekly schedule: one row per day for the seven days that end with the next game, up to four panels a day.
// 84A21D48 takes those two dates and picks the ready-made plan for that many days. Nothing calls it any more.
bool Week(PPCContext& ctx, u8* base, u32 menu) {
  Call(sub_84A1FD00, ctx, base);     // franchise.iff
  Call(sub_846E5AD8, ctx, base, 0);  // wait until it is loaded
  u32 team = Call(sub_849DEAE8, ctx, base), now = Call(sub_849F9388, ctx, base);
  for (u32 week = 0; week < 16; ++week) {
    for (u32 i = 0, n = Call(sub_849DE568, ctx, base, week); i < n; ++i) {
      u32 game = Call(sub_849F4988, ctx, base, week, i);
      if (!game || base[game] == 3) continue;  // 3 = played
      u32 home = Call(sub_8467D658, ctx, base, Half(base, game + 2)), away = Call(sub_8467D658, ctx, base, Half(base, game + 4));
      if (home != team && away != team) continue;
      u32 end = Word(base, game + 16), start = end;
      for (int d = 0; d < 6; ++d) start = Call(sub_84751BC0, ctx, base, start);
      Call(sub_849FA760, ctx, base, week);
      Call(sub_849FA740, ctx, base, i);
      Call(sub_84A21D48, ctx, base, start, end);
      Log("week %u game %u, today %s, plan from %s to %s, grid %08X", week, i, Date(now).c_str(), Date(start).c_str(), Date(end).c_str(), Word(base, 0x85212CF8 + 52));
      Call(sub_846F8A60, ctx, base, menu, 0x820E1908);
      Log("menu opened");
      return true;
    }
  }
  Log("STOP: no game left for the user's team");
  return false;
}

void Screen(PPCContext& ctx, u8* base) {
  u32 menu = Word(base, 0x84FEF500);
  Log("opening screen: %s", screen);
  showing = true;
  if (!std::strcmp(screen, "show")) {
    Call(sub_84B00948, ctx, base, menu);  // builds the show, opens its menu and returns when the show ends
    Log("SHOW ENDED at segment %u of %u", Word(base, kShow + 4100), Word(base, kShow + 4096));
  } else if (!std::strcmp(screen, "week")) {
    Week(ctx, base, menu);
    return;  // an ordinary menu: the game's own loop runs it from here
  } else {
    Log("STOP: no such screen");
  }
  showing = false;
}

// ---- The Franchise desk ----
// The game's side menus are records of 72 bytes: title, name, ..., +28 buttons, +44 layout, +60 how many.
// A button is 96 bytes: kind (10 runs a function, 11 opens a side menu, 12 a full one), label, +8 that menu, +52 function,
// +56 a function that can hide it, +80 its live state, whose second word points back to the button.
// New ones are made in fresh memory, so the game's own menus are not changed.
constexpr u32 kMainNav = 0x820F4350, kSeasonNav = 0x820F4098, kReport = 0x820F4050, kGameplan = 0x820F3FC0;
constexpr u32 kSave = 0x820DFB90, kLoad = 0x82009018;  // Season's own. The file holds the league and its calendar
constexpr u32 kSchedule = 0x820F3CA0;  // SeasonMenu_TeamSchedule
constexpr u32 kNavStack = 0x8500DB98;  // {menu, chosen button} pairs, with the depth at +2040
enum { kNone, kPlay, kSim, kShowAction, kPrep, kQuit, kGames, kYears, kTeam = 100 };
struct Button { std::string label; u32 action, side, full = 0; };
std::map<u32, u32> actions;  // button -> action
u32 heap = 0, main_nav = 0, desk_nav = 0, pending = 0, reopen = 0;
u32 home = 0;  // the full menu the desk sits on. The desk comes back once this one is showing again

u32 Take(u32 size) {
  static u32 left = 0;
  size = (size + 15) & ~15u;
  if (size > left) heap = rex::kernel::GetProcessRuntime()->GetGuestHeap().SystemHeapAlloc(left = 0x8000);
  left -= size;
  heap += size;
  return heap - size;
}
u32 NewText(u8* base, const std::string& s) {
  u32 a = Take(2 * u32(s.size()) + 2);
  for (size_t i = 0; i <= s.size(); ++i) base[a + 2 * i] = 0, base[a + 2 * i + 1] = i < s.size() ? u8(s[i]) : 0;
  return a;
}
void NewButton(u8* base, u32 at, const Button& b) {
  std::memset(base + at, 0, 96);
  Store(base, at, b.full ? 12 : b.side ? 11 : 10);
  Store(base, at + 4, NewText(base, b.label));
  Store(base, at + 8, b.full ? b.full : b.side);
  if (b.action) Store(base, at + 52, 0x84A1FE68), actions[at] = b.action;
}
u32 NewSideMenu(u8* base, const std::string& title, const std::string& name, const std::vector<Button>& buttons) {
  u32 menu = Take(72), at = Take(96 * u32(buttons.size()));
  std::memcpy(base + menu, base + kSeasonNav, 72);
  Store(base, menu, NewText(base, title));
  Store(base, menu + 4, NewText(base, name));
  Store(base, menu + 28, at);
  Store(base, menu + 60, u32(buttons.size()));
  for (size_t i = 0; i < buttons.size(); ++i) NewButton(base, at + 96 * u32(i), buttons[i]);
  return menu;
}

void BuildDesk(PPCContext& ctx, u8* base) {
  std::vector<std::pair<std::string, u32>> teams;
  for (u32 i = 0; i < 24; ++i) teams.push_back({Text(base, Word(base, Call(sub_8474D980, ctx, base, i) + 168)), i});
  std::sort(teams.begin(), teams.end());
  std::vector<Button> groups;
  groups.push_back({"Load", 0, 0, kLoad});
  for (u32 g = 0; g < 24; g += 8) {
    std::vector<Button> eight;
    for (u32 i = g; i < g + 8; ++i) eight.push_back({teams[i].first, kTeam + teams[i].second, 0});
    std::string label = teams[g].first + " to " + teams[g + 7].first;
    groups.push_back({label, 0, NewSideMenu(base, "Team", "Franchise_Teams" + std::to_string(g / 8), eight)});
  }
  u32 pick = NewSideMenu(base, "Franchise", "Franchise_ChooseTeam", groups);
  // The main menu, with a Franchise button after Season
  u32 count = Word(base, kMainNav + 60), from = Word(base, kMainNav + 28), at = Take(96 * (count + 1));
  main_nav = Take(72);
  std::memcpy(base + main_nav, base + kMainNav, 72);
  Store(base, main_nav + 28, at);
  Store(base, main_nav + 60, count + 1);
  for (u32 i = 0; i < count; ++i) std::memcpy(base + at + 96 * (i + (i > 2)), base + from + 96 * i, 80), std::memset(base + at + 96 * (i + (i > 2)) + 80, 0, 16);
  NewButton(base, at + 96 * 3, {"Franchise", 0, pick});
  // Side menus show eight buttons at most
  u32 leave = NewSideMenu(base, "Save", "Franchise_Save", {{"Save", 0, 0, kSave}, {"Quit Franchise", kQuit, 0}});
  desk_nav = NewSideMenu(base, "FRANCHISE", "Franchise_Desk", {
      {"Play Next Game", kPlay, 0},
      {"Sim Next Week", kSim, 0},
      {"Schedule", kGames, 0},
      {"SportsCenter", kShowAction, 0},
      {"Weekly Prep", kPrep, 0},
      {"League Report", 0, kReport},
      {"Gameplan", 0, kGameplan},
      {"Save or Quit", 0, leave},
  });
  Log("desk ready: main menu %08X, desk %08X", main_nav, desk_nav);
}

void Tell(PPCContext& ctx, u8* base, const std::string& s) {
  static u32 at = Take(512);
  for (size_t i = 0; i <= s.size() && i < 250; ++i) base[at + 2 * i] = 0, base[at + 2 * i + 1] = i < s.size() ? u8(s[i]) : 0;
  Log("telling the user: %s", s.c_str());
  Call(sub_846E5978, ctx, base, Word(base, 0x84FEF500), at);
}

u32 WeekOf(PPCContext& ctx, u8* base, u32 date) {
  u32 week = 0;
  while (week < 19 && Call(sub_849DE350, ctx, base, week + 1) <= date) ++week;
  return week;
}

// Simulates one week of games. The schedule screen cannot draw the empty schedule of the offseason and the offseason
// has no screens of its own yet, so that runs through to the next opening week.
void Advance(PPCContext& ctx, u8* base) {
  int before = games;
  u32 phase = Word(base, kState + 4), year = Word(base, kState + 20), coach = job;
  auto next_game = [&] { return Call(sub_849DDA88, ctx, base); };
  auto week = [&] { return WeekOf(ctx, base, Word(base, kState + 12)); };
  constexpr u32 kTitleWeek = 18;
  const std::string over = "Your team has no more games this season. Sim Next Week goes on.";
  if (play && phase == 9 && week() >= kTitleWeek && !next_game()) return play = false, Tell(ctx, base, over);
  running = true;
  launched = false;
  stuck = 0;
  bool ok = true;
  u32 ends = 0, ended = ~0u;  // weeks finished while looking for the user's game
  for (int i = 0; i < 1500 && (ok = Step(ctx, base)) && !launched; ++i) {
    u32 now = Word(base, kState + 4);
    if (now != 8 && now != 9) continue;
    if (now != phase && (!play || Word(base, kState + 20) != year)) break;
    u32 next = next_game(), at = week();
    if (games == before || (next && WeekOf(ctx, base, next) == at)) continue;
    if (!play || at >= kTitleWeek) break;
    // The first week may only be the rest of the one the user already played
    if (at != ended) ended = at, ++ends;
    if (ends == 2) break;
  }
  bool looked = play && !launched && ok;
  running = play = false;
  if (launched) return;
  Log("advanced: %d games, phase %u, date %s", games - before, Word(base, kState + 4), Date(Word(base, kState + 12)).c_str());
  if (!ok) Tell(ctx, base, "The league could not go on. See franchise.log.");
  if (looked && Word(base, kState + 20) == year) Tell(ctx, base, over);
  if (Word(base, kState + 20) != year) {
    Call(sub_84A54C80, ctx, base, Word(base, 0x84FEF500));  // open the schedule again with the new games
    home = kSchedule;
    Tell(ctx, base, "The offseason is over. Season " + std::to_string(Word(base, kState + 20) + 1) + " is about to start.");
  }
  if (coach != job) Tell(ctx, base, "You were fired. You now coach the " + Text(base, Word(base, Call(sub_8467D658, ctx, base, job) + 168)) + ".");
}

// The last of the eight personal playbooks, which a Franchise team borrows. See sub_84AE8F50.
constexpr u32 kPlaybook = 0x852769E0;
std::vector<u8> playbook;  // what was in it before the Franchise
void KeepPlaybook(PPCContext& ctx, u8* base) {
  Call(sub_84AE8948, ctx, base);  // fills the eight, once
  playbook.assign(base + kPlaybook, base + kPlaybook + 32288);
}

void Do(PPCContext& ctx, u8* base, u32 action) {
  u32 menu = Word(base, 0x84FEF500);
  Log("desk action %u", action);
  if (action == kQuit) {
    static u32 ask = NewText(base, "Quit this Franchise? Anything since your last save will be lost.");
    if (Call(sub_846E59E8, ctx, base, menu, ask) != 1) return;
    Call(sub_849DEFD8, ctx, base, menu);  // Season's own way out
    Call(sub_846F9018, ctx, base, menu, 0x820F6D38);
    league = false;
    return;
  }
  Call(sub_846F5798, ctx, base, menu);  // close the side menu
  if (action == kYears) {  // for a test only: ten years without a stop
    u32 end = Word(base, kState + 20) + 10;
    running = true;
    stuck = 0;
    for (int i = 0; i < 3000 && Word(base, kState + 20) < end && Step(ctx, base); ++i) {}
    running = false;
    return Log("ten more years: year %u, %d games, %u tacklers picked on kicks", Word(base, kState + 20), games, kicks);
  }
  if (action == kGames) return void(Call(sub_84A54C80, ctx, base, menu));
  home = Call(sub_846F89C8, ctx, base, menu);
  reopen = 30;
  if (action >= kTeam) {
    running = true;
    // The league numbers its teams itself, so find the chosen one by name after it is set up.
    std::string name = Text(base, Word(base, Call(sub_8474D980, ctx, base, action - kTeam) + 168));
    job = 0;
    while (job < 23 && Text(base, Word(base, Call(sub_8467D658, ctx, base, job) + 168)) != name) ++job;
    KeepPlaybook(ctx, base);
    bool ok = Begin(ctx, base, job);
    u32 team = Call(sub_849DEAE8, ctx, base);
    Log("chosen %s, team %u, coaching %s", name.c_str(), job, team ? Text(base, Word(base, team + 168)).c_str() : "none");
    for (int i = 0; ok && i < 50 && Word(base, kState + 4) != 8; ++i) ok = Step(ctx, base);
    running = false;
    if (fail_start) ok = fail_start = false;
    if (!ok) {
      Call(sub_849DEFD8, ctx, base, menu);  // or the half-made league would look like a loaded one
      Call(sub_846F9018, ctx, base, menu, 0x820F6D38);  // team select, as when quitting
      return Tell(ctx, base, "The league could not start. See franchise.log.");
    }
    Call(sub_84A54C80, ctx, base, menu);  // Season's schedule screen, which becomes the home of the desk
    home = kSchedule;
  } else if (action == kPlay) {
    play = true;
    Advance(ctx, base);
    if (launched) reopen = 0;
  } else if (action == kSim) {
    Advance(ctx, base);
  } else if (action == kShowAction) {
    if (Word(base, kState + 4) == 8 && i32(Call(sub_84B008D8, ctx, base)) < 0) return Tell(ctx, base, "SportsCenter comes on after the first week of games.");
    showing = true;
    Call(sub_84B00948, ctx, base, menu);
    showing = false;
  } else if (action == kPrep) {
    if (Word(base, kState + 4) != 8 || !Week(ctx, base, menu)) Tell(ctx, base, "Weekly Prep needs a regular season game.");
    else reopen = 0;
  }
}

// For a scripted test: notes which menu is open.
void Drive(PPCContext& ctx, u8* base) {
  static u32 frame = 0, menu_was = 0, nav_was = 0, choice_was = 0;
  u32 menu = Word(base, 0x84FEF500), depth = Word(base, kNavStack + 2040);
  ++frame;
  u32 now = Call(sub_846F89C8, ctx, base, menu), nav = depth ? Word(base, kNavStack + 8 * (depth - 1)) : 0;
  u32 choice = depth ? Word(base, kNavStack + 8 * (depth - 1) + 4) : 0;
  if (now != menu_was || nav != nav_was || choice != choice_was)
    Log("frame %u: menu %s, side menu %s, choice %08X", frame, now ? Text(base, Word(base, now + 4)).c_str() : "none", nav ? Text(base, Word(base, nav + 4)).c_str() : "none", choice);
  menu_was = now, nav_was = nav, choice_was = choice;
}
}  // namespace

REX_HOOK_RAW(sub_84A1FE68) {  // a desk button. Nothing in the game calls this one, so its address is free to use
  auto it = actions.find(Word(base, ctx.r4.u32 + 4));
  if (it != actions.end()) pending = it->second;
}

REX_HOOK_RAW(sub_84A561F8) {  // Start on the schedule. Season's own way to simulate skips the Franchise calendar
  if (!league || !desk_nav) return __imp__sub_84A561F8(ctx, base);
  static u32 ask = NewText(base, "Play your next game?");
  if (Call(sub_846E59E8, ctx, base, ctx.r3.u32, ask) == 1) pending = kPlay;
}

static u32 told = 99;  // the year of the last such news
GAME(84A55AE0);
REX_HOOK_RAW(sub_84A55AE0) {  // the user's season is over: r4 is the news. Season mode then offers to quit
  if (!league || !desk_nav) return __imp__sub_84A55AE0(ctx, base);
  u32 year = Word(base, kState + 20), text = ctx.r4.u32;
  if (Word(base, 0x84E56508 + 252) >= 3 && told != year) {
    told = year;
    Call(sub_846E5978, ctx, base, ctx.r3.u32, text);
  }
  ctx.r3.u64 = 0;
}

REX_HOOK_RAW(sub_849DEFD8) {  // shut the league down
  bool was = league && desk_nav;
  bool changed = !playbook.empty() && std::memcmp(base + kPlaybook, playbook.data(), playbook.size());
  __imp__sub_849DEFD8(ctx, base);
  league = false;
  if (!was) return;
  if (!playbook.empty()) std::memcpy(base + kPlaybook, playbook.data(), playbook.size());
  Log("league shut down, the borrowed playbook %s", changed ? "was put back" : "had not changed");
  told = 99, reopen = pending = 0;
  copied = false;  // the next league makes rookies from its own players
}

REX_HOOK_RAW(sub_84AE8C40) {  // a roster or Season file brings its own eight playbooks
  PPCContext saved = ctx;
  if (!league && desk_nav) KeepPlaybook(ctx, base);
  ctx = saved;
  __imp__sub_84AE8C40(ctx, base);
}

REX_HOOK_RAW(sub_84AE8F50) {  // a team's personal playbook
  u32 team = ctx.r3.u32;
  __imp__sub_84AE8F50(ctx, base);
  // The game has eight, for created teams only. The depth chart crashes without one, so a Franchise team uses the last.
  // It is saved with the league, and the old one is put back when the league closes.
  if (!ctx.r3.u32 && league && desk_nav && team && team == Word(base, 0x851D9480)) ctx.r3.u64 = kPlaybook;
}

REX_HOOK_RAW(sub_846F45E0) {  // open a side menu: r4 is the button it belongs to, or 0 for the first one
  if (desk_nav && !ctx.r4.u32) {
    if (ctx.r5.u32 == kMainNav) ctx.r5.u64 = league ? desk_nav : main_nav;
    else if (ctx.r5.u32 == kSeasonNav && league) ctx.r5.u64 = desk_nav;
  }
  __imp__sub_846F45E0(ctx, base);
}

// A controller for a scripted test, since nobody is holding one. APF_FRANCHISE_DRIVE lists presses as
// seconds:button pairs, such as 3:s,4.5:a. Buttons: a b x y, s start, u d l r, t right trigger,
// n ten years without a stop, f makes the next new league fail,
// w changes the game's speed to APF_SPEED, q ends the test.
GAME(8468F550);
REX_HOOK_RAW(sub_8468F550) {  // buttons just pressed. A button stops the game's own simulation part of the way
  if (running && desk_nav) return void(ctx.r3.u64 = 0);
  __imp__sub_8468F550(ctx, base);
}

GAME(846518E8);
REX_HOOK_RAW(sub_846518E8) {  // a random number from r3 to r4, both included
  // The game simulation picks a tackler on kicks with 0 to 32, but a team has 32 players there, 0 to 31. The last one
  // reads the number after the list as a player and rarely crashes. This is in the original game, so Season has it too.
  bool kick = ctx.r4.u32 == 32 && !ctx.r3.u32 && ctx.lr >= 0x84AC9668 && ctx.lr < 0x84AC9D10;
  if (kick) ctx.r4.u64 = 31, ++kicks;
  __imp__sub_846518E8(ctx, base);
}

GAME(84BEA358);
REX_HOOK_RAW(sub_84BEA358) {  // read a controller: r3 is which one, r4 is where its state goes
  static const char* at = std::getenv("APF_FRANCHISE_DRIVE");
  static bool down = false;
  if (!at || !desk_nav || ctx.r3.u32) return __imp__sub_84BEA358(ctx, base);
  static auto last = std::chrono::steady_clock::now();
  u32 state = ctx.r4.u32, buttons = 0;
  float wait = 0;
  char key = 0;
  __imp__sub_84BEA358(ctx, base);
  float passed = std::chrono::duration<float>(std::chrono::steady_clock::now() - last).count();
  if (std::sscanf(at, "%f:%c", &wait, &key) == 2 && passed >= wait) {
    bool first = !down;
    if (first) Log("PRESS %c", key);
    down = true;
    if (key == 'q') std::_Exit(0);
    if (const char* speed = std::getenv("APF_SPEED"); speed && key == 'w') key = '_', rex::Clock::SetGuestTimeScalar(std::atof(speed));
    if (key == 'f') key = '_', fail_start = true;
    if (key == 'n') key = '_', pending = first ? kYears : 0;
    const char* names = "udlrs___  __abxy";  // the bit of each button
    buttons = key == 't' ? 0 : 1u << (std::strchr(names, key) ? std::strchr(names, key) - names : 0);
    if (passed >= wait + .1f) {
      down = false, buttons = 0, last = std::chrono::steady_clock::now();
      at = std::strchr(at, ',') ? std::strchr(at, ',') + 1 : "";
    }
  }
  std::memset(base + state + 4, 0, 12);
  if (down && key == 't') base[state + 7] = 255;
  base[state + 4] = u8(buttons >> 8), base[state + 5] = u8(buttons);
  ctx.r3.u64 = 0;
}

bool Desk(PPCContext& ctx, u8* base) {  // each frame when APF_FRANCHISE is set
  static const bool on = std::getenv("APF_FRANCHISE"), test = std::getenv("APF_FRANCHISE_DRIVE");
  if (!on) return false;
  if (running) return true;
  PPCContext saved = ctx;
  if (!desk_nav) {
    if (!Word(base, 0x84FEF500) || !Word(base, 0x8505D78C + 8) || !Call(sub_8474D980, ctx, base, 23)) return ctx = saved, true;
    began = std::chrono::steady_clock::now();
    if (const char* path = std::getenv("APF_FRANCHISE_LOG")) out = std::fopen(path, "w");
    BuildDesk(ctx, base);
  }
  if (test) Drive(ctx, base);
  if (!league && Word(base, kState) == 2 && Word(base, kEvents) > 20) {  // a Franchise was loaded. Season has no calendar
    u32 team = Call(sub_849DEAE8, ctx, base);
    league = true;
    job = Call(sub_8467D6B8, ctx, base, team);
    Call(sub_849F7498, ctx, base, team);
    Log("Franchise loaded, coaching team %u", job);
    State(ctx, base, "loaded");
  }
  if (pending) {
    u32 action = pending;
    pending = 0;
    Do(ctx, base, action);
  } else if (reopen && Call(sub_846F89C8, ctx, base, Word(base, 0x84FEF500)) == home && !--reopen) {
    if (!Call(sub_846F5508, ctx, base)) Call(sub_846F5518, ctx, base, Word(base, 0x84FEF500), kMainNav);
  }
  ctx = saved;
  return true;
}

REX_HOOK_RAW(sub_84691268) {  // one frame
  __imp__sub_84691268(ctx, base);
  if (Desk(ctx, base)) return;
  if (showing && !std::strcmp(screen, "week")) {
    static u32 frame = 0;
    if (++frame % 120 == 0) Log("  frame %u: row %u column %u job %u scroll %d", frame, Word(base, 0x85212CF8 + 20), Word(base, 0x85212CF8 + 24), Word(base, 0x85212CF8 + 28), i32(Word(base, 0x85212CF8 + 16)));
    // Nobody is at the controls: go right to the day of the game, back to Wednesday, down one, and press A.
    PPCContext saved = ctx;
    u32 menu = Word(base, 0x84FEF500), row = Word(base, 0x85212CF8 + 20);
    if (frame > 180 && frame <= 660 && frame % 15 == 0 && row < 6) Call(sub_84A21978, ctx, base, menu);
    if (frame > 840 && frame < 1200 && frame % 15 == 0 && row > 1) Call(sub_84A21838, ctx, base, menu);
    if (frame == 1230) Call(sub_84A21740, ctx, base, menu);
    ctx = saved;
    if (frame == 1320) {
      Log("press A at row %u column %u job %u", row, Word(base, 0x85212CF8 + 24), Word(base, 0x85212CF8 + 28));
      Call(sub_84A21C00, ctx, base, menu);
      Log("back from the job");
    }
    ctx = saved;
    if (frame == 1700) {
      Log("test finished");
      std::_Exit(0);
    }
  } else if (showing) {
    static u32 frame = 0, last = ~0u;
    u32 at = Word(base, kShow + 4100);
    if (at != last || ++frame % 120 == 0) Log("  frame %u: segment %u of %u, %08X", frame, at, Word(base, kShow + 4096), at < 512 ? Word(base, kShow + 8 * at) : 0);
    static u32 since = 0;
    if (at != last) since = 0;
    last = at;
    // The last page stays until a button is pressed. Nobody is at the controls, so move on after ten seconds.
    if (++since == 600 && at + 1 == Word(base, kShow + 4096)) Store(base, kShow + 4112, 1);
  }
  static const char* path = std::getenv("APF_FRANCHISE_LOG");
  static int frames = 0;
  if (!path || running || finished) return;
  PPCContext saved = ctx;
  bool ready = Word(base, 0x84FEF500) && Word(base, 0x8505D78C + 8) && Call(sub_8474D980, ctx, base, 23);
  frames = ready ? frames + 1 : 0;
  if (frames > 600 && (out = std::fopen(path, "w"))) {
    running = true;
    screen = std::getenv("APF_FRANCHISE_SCREEN");
    began = std::chrono::steady_clock::now();
    Run(ctx, base);
    if (screen) {
      running = false;  // real menus from here on
      finished = true;  // the screen runs its own frames, so do not start again
      Screen(ctx, base);
      if (showing) {
        ctx = saved;
        return;
      }
    }
    Log("test finished");
    std::fclose(out);
    running = false;
    finished = true;
    std::_Exit(0);  // the league state no longer matches the menus, so do not carry on
  }
  ctx = saved;
}

REX_HOOK_RAW(sub_846E5408) {  // every dialog
  if (!running) return __imp__sub_846E5408(ctx, base);
  Log("    dialog: %s", Text(base, ctx.r5.u32).c_str());
  ctx.r3.u64 = 0;
}

REX_HOOK_RAW(sub_8475EA00) {  // progress message
  if (!running) return __imp__sub_8475EA00(ctx, base);
  Log("    message: %s", Text(base, ctx.r3.u32).c_str());
}

REX_HOOK_RAW(sub_846F8A60) {  // open a menu
  if (!running) return __imp__sub_846F8A60(ctx, base);
  Log("    would open menu: %s", Text(base, Word(base, ctx.r4.u32 + 4)).c_str());
}

REX_HOOK_RAW(sub_846F8B80) {  // close a menu
  if (!running) return __imp__sub_846F8B80(ctx, base);
  Log("    would close the menu");
}

// The calendar's weekly event is an empty function, so the current week stays at 0 all season. The awards for the
// week then run after every game, past the four places each week has, into other weeks' records. Season
// mode's menu sets the week from the game being played, so do the same here.
void SetWeek(PPCContext& ctx, u8* base, u32 game) {
  PPCContext saved = ctx;
  u32 date = Word(base, kState + 12), week = 0;
  while (week < 19 && Call(sub_849DE350, ctx, base, week + 1) <= date) ++week;
  Call(sub_849FA760, ctx, base, week);
  // Each game's highlights go to a slot by its place in the week. A wrong place writes outside the slots.
  u32 place = 0, n = Call(sub_849DE568, ctx, base, week);
  while (place < n && Call(sub_849F4988, ctx, base, week, place) != game) ++place;
  if (place == n) Log("    game %08X is not in week %u", game, week);
  Call(sub_849FA740, ctx, base, place < n ? place : 0);
  ctx = saved;
}

REX_HOOK_RAW(sub_8496A998) {  // the week's awards, when its last game is over
  u32 week = ctx.r3.u32;
  __imp__sub_8496A998(ctx, base);
  if (league && week < 20) Log("    week %u is over, %u awards", week, Word(base, 0x84F38900 + 15320 + 324 * week));
}

REX_HOOK_RAW(sub_8467FA58) {  // run a calendar event
  if (!league) return __imp__sub_8467FA58(ctx, base);
  u32 date = ctx.r3.u32, type = 99, entry = 0;
  for (u32 i = 0, n = Word(base, kEvents); i < n && i < 100; ++i) {
    u32 p = kEvents + 8 + 20 * i;
    if (Word(base, p) == date && !Word(base, p + 12)) { type = Word(base, p + 4); entry = p; break; }
  }
  if (type == 24) {  // has no function, so the game would repeat it forever: mark it done
    Store(base, entry + 12, 1);
    ctx.r3.u64 = 1;
    return;
  }
  Log("    event type %u starts, %s", type, Date(date).c_str());
  __imp__sub_8467FA58(ctx, base);
  Log("    event type %u returned %u, phase %u", type, ctx.r3.u32, Word(base, kState + 4));
  if (type == 13 && !ctx.r3.u32) fired = true;  // the coach career check ended the user's job
}

REX_HOOK_RAW(sub_849DDB18) {  // play or simulate this game?
  if (!running) return __imp__sub_849DDB18(ctx, base);
  u32 game = ctx.r3.u32;
  if (play && (Half(base, game + 2) == job || Half(base, game + 4) == job)) {
    Log("playing the game at %08X, week %u", game, base[game + 20]);
    SetWeek(ctx, base, game);
    play = running = false;  // the game's menus may open again
    launched = true;
    ctx.r3.u64 = 0;
    return;
  }
  ctx.r3.u64 = 1;  // simulate
}

REX_HOOK_RAW(sub_849DDE78) {  // simulate a game
  if (league) {
    ++games;
    SetWeek(ctx, base, ctx.r3.u32);
  }
  __imp__sub_849DDE78(ctx, base);
}

GAME(849FC2E8); GAME(849DE0D0);
REX_HOOK_RAW(sub_849FC2E8) {  // a game the user played is over: put it in the league
  __imp__sub_849FC2E8(ctx, base);
  if (!league) return;
  PPCContext saved = ctx;
  u32 game = Call(sub_849DE0D0, ctx, base);
  int away = 0, home_score = 0;
  for (int i = 0; i < 5; ++i) home_score += base[game + 6 + i], away += base[game + 11 + i];
  Log("the user's game is over: home %s %d, away %s %d, status %u", Text(base, Word(base, Call(sub_8467D658, ctx, base, Half(base, game + 2)) + 168)).c_str(), home_score,
      Text(base, Word(base, Call(sub_8467D658, ctx, base, Half(base, game + 4)) + 168)).c_str(), away, base[game]);
  ++games;
  ctx = saved;
}

REX_HOOK_RAW(sub_849EDC20) {  // schedule the year's events
  if (!league) return __imp__sub_849EDC20(ctx, base);
  // The 50 entries at 820D97C8 are {week, month, day, unused, type}, with week 255 for a fixed date.
  // They fit a year with 4 preseason weeks, 17 season weeks and a first season in 2006. This game has
  // 16 weeks, no preseason and starts in 2007, so weeks and years are shifted to match.
  SortSchedule(base);
  u32 year = Word(base, kState + 20);
  for (u32 at = 0x820D97C8; at < 0x820D97C8 + 400; at += 8) {
    u32 week = base[at], month = base[at + 1], day = base[at + 2], type = Word(base, at + 4), date;
    if (week == 255) {
      ctx.r3.u64 = (month > 7 ? 2007 : 2008) + year;
      ctx.r4.u64 = month;
      ctx.r5.u64 = day;
      ctx.r6.u64 = ctx.r7.u64 = 0;
      sub_847516A8(ctx, base);
      date = ctx.r3.u32;
    } else {
      if (type == 2 && (week < 4 || week > 19)) continue;  // no such week here
      week = week < 4 ? 0 : week < 21 ? week - 4 : week - 5;
      date = Call(sub_849DE350, ctx, base, week);
    }
    ctx.r3.u64 = type;
    ctx.r4.u64 = 0;
    ctx.r5.u64 = date;
    ctx.r6.u64 = 0;
    sub_8467F760(ctx, base);
  }
  Log("    scheduled year %u, %u events", year, Word(base, kEvents));
}

REX_HOOK_RAW(sub_849F39C0) {  // set up the playoffs
  if (!league) return __imp__sub_849F39C0(ctx, base);
  // This one fills a 12-team bracket and an all-star game that the schedule has no room for, and
  // crashes. Season mode's own version fills the 8-team bracket the schedule does have.
  Log("    using the Season playoff bracket");
  sub_849F5068(ctx, base);
}

REX_HOOK_RAW(sub_849EDA18) {  // end of the year
  if (!league) return __imp__sub_849EDA18(ctx, base);
  // It first drops the last two teams, which the original playoff setup adds for the all-star game.
  // Those were not added here, so count two empty slots for it to drop.
  Store(base, kState + 8, Word(base, kState + 8) + 2);
  year_end = true;
  __imp__sub_849EDA18(ctx, base);
  year_end = false;
  Log("    year is now %u, %u teams", Word(base, kState + 20), Word(base, kState + 8));
}

// At the end of the year the game asks who won and lost the title game (week 20) and the round before
// (week 18). Here those are weeks 18 and 17.
void FixWeek(PPCContext& ctx) {
  if (year_end) ctx.r3.u64 = ctx.r3.u32 == 20 ? 18 : ctx.r3.u32 == 18 ? 17 : ctx.r3.u32;
}
REX_HOOK_RAW(sub_849FA2D8) { FixWeek(ctx); __imp__sub_849FA2D8(ctx, base); }
REX_HOOK_RAW(sub_849FA340) { FixWeek(ctx); __imp__sub_849FA340(ctx, base); }

REX_HOOK_RAW(sub_849E3AB0) {  // a team's rank in the league
  if (!league) return __imp__sub_849E3AB0(ctx, base);
  // The original always ranks 32 teams. This league has 24, so it runs into empty slots.
  u32 team = ctx.r3.u32, n = Word(base, kState + 8), sp = ctx.r1.u32, rank = 0;
  ctx.r1.u32 = sp - 256;
  u32 list = ctx.r1.u32 + 80;
  if (n > 32) n = 32;
  for (u32 i = 0; i < n; ++i) Store(base, list + 4 * i, Call(sub_8467D658, ctx, base, i));
  Call(sub_849F3740, ctx, base, list, n);
  while (rank < n && Word(base, list + 4 * rank) != team) ++rank;
  ctx.r1.u32 = sp;
  ctx.r3.u64 = rank;
}

REX_HOOK_RAW(sub_849E8B68) {  // make the year's schedule
  if (!league || !Word(base, kState + 20)) return __imp__sub_849E8B68(ctx, base);
  // The original rearranges the games around fixed NFL holiday games and crashes with these teams.
  // Stand-in: the same games 52 or 53 weeks later, which keeps the weekdays and an early September start, with
  // empty playoff games.
  sub_84969D58(ctx, base);  // the original's first step, which clears the season's records
  u32 table = Word(base, 0x851D18FC), n = Word(base, 0x851D1904);
  if (n > 400) return Log("    schedule not found");
  using namespace std::chrono;
  auto later = [](u32 d, int by) {
    return year_month_day{sys_days{year{int(2000 + (d >> 25))} / int((d >> 21 & 15) + 1) / int(d >> 16 & 31)} + days{by}};
  };
  year_month_day first = later(Word(base, table + 16), 364);
  int by = first.month() == September && unsigned(first.day()) >= 5 ? 364 : 371;
  for (u32 i = 0; i < n; ++i) {
    u32 g = table + 24 * i, d = Word(base, g + 16);
    year_month_day day = later(d, by);
    Store(base, g + 16, u32(int(day.year()) - 2000) << 25 | (unsigned(day.month()) - 1) << 21 | unsigned(day.day()) << 16 | (d & 0xFFFF));
    base[g] = 0;
    std::memset(base + g + 6, 0, 10);
    if (i >= 192) std::memset(base + g + 2, 0xFF, 4);
  }
  Store(base, 0x851D190C, 0);  // next game
  Log("    copied last year's %u games to %s", n, Date(Word(base, table + 16)).c_str());
}

// The rookie maker blends two template players per position, a strong one and a weak one. This game's
// roster has no templates, so two players at that position stand in for them. They are copies of the
// players on teams when a new league starts, or at the first offseason after a load.
struct Donor { std::array<u8, 332> player; double overall; bool face; };
std::array<std::vector<Donor>, 17> donors;
u32 templates = 0;  // two 332-byte records on the stack while rookies are being made
u32 seed = 2008;
u32 Pick(u32 n) { seed = seed * 1664525 + 1013904223; return (seed >> 8) % n; }

REX_HOOK_RAW(sub_847469D8) {  // template player by number: position * 2, plus 1 for the weak one
  if (!league || !templates) return __imp__sub_847469D8(ctx, base);
  u32 index = ctx.r3.u32, position = index / 2, strong = templates, weak = templates + 332;
  ctx.r3.u64 = 0;
  if (position >= 17 || donors[position].size() < 2) return Log("    no players to copy at position %u", position);
  if (!(index & 1)) {  // the strong one is always asked for first, so choose both now
    auto& d = donors[position];
    u32 a = Pick(u32(d.size())), b = Pick(u32(d.size()) - 1);
    if (b >= a) ++b;
    if (d[a].overall < d[b].overall) std::swap(a, b);
    std::memcpy(base + strong, d[a].player.data(), 332);
    std::memcpy(base + weak, d[b].player.data(), 332);
    // The abilities in bytes 36 to 47 come from the weaker player, so rookies copy fewer from stars.
    // Six others (words 24 and 28, such as Deep Threat and Return Specialist) still start from the stronger one.
    std::memcpy(base + strong + 36, base + weak + 36, 12);
    // The original picks these fields between the weak and strong values and needs weak <= strong.
    // Looks (word 12 and 20) stay together with the copied face. Jersey numbers just get put in order.
    auto keep = [&](u32 at, u32 mask) { Store(base, weak + at, (Word(base, weak + at) & ~mask) | (Word(base, strong + at) & mask)); };
    if (!d[a].face) {  // stars have their own head file and no face data, so borrow another player's face
      std::vector<const Donor*> faces;
      for (auto& x : d) if (x.face) faces.push_back(&x);
      if (faces.empty()) return Log("    no face to copy at position %u", position);
      auto& f = faces[Pick(u32(faces.size()))]->player;
      std::memcpy(base + strong + 56, f.data() + 56, 130);
      auto word = [&](u32 at) { return u32(f[at]) << 24 | f[at + 1] << 16 | f[at + 2] << 8 | f[at + 3]; };
      for (u32 at : {12, 20}) Store(base, strong + at, (Word(base, strong + at) & ~(7u << 22)) | (word(at) & (7u << 22)));
    }
    keep(12, 7u << 22);
    keep(20, 7u << 22);
    u32 hi = Word(base, strong + 32), lo = Word(base, weak + 32);
    if ((hi & 0xFE) < (lo & 0xFE)) {
      Store(base, strong + 32, (hi & ~0xFEu) | (lo & 0xFE));
      Store(base, weak + 32, (lo & ~0xFEu) | (hi & 0xFE));
    }
  }
  ctx.r3.u64 = index & 1 ? weak : strong;
}

REX_HOOK_RAW(sub_849E5998) {  // make new players
  if (!league) return __imp__sub_849E5998(ctx, base);
  // Empty in this game. The function that makes rookies until a counter reaches zero is still here,
  // but nothing calls it, so set its counter and call it.
  u32 count = ctx.r3.u32, roster = Word(base, 0x8505D78C + 8), table = Word(base, roster + 4), n = Word(base, roster);
  Players(base);
  if (!copied) for (auto& d : donors) d.clear();
  for (u32 t = 0; !copied && t < 24; ++t) {
    u32 team = Call(sub_8474D980, ctx, base, t);
    for (u32 k = 0; team && k < base[team + 197]; ++k) {
      u32 p = Word(base, team + 4 * k);
      if (!p || base[p + 52] >= 17) continue;
      Donor d;
      std::memcpy(d.player.data(), base + p, 332);
      std::memset(d.player.data() + 224, 0xFF, 46);  // links to the player's own stat lines, not to be shared
      d.face = std::any_of(base + p + 56, base + p + 186, [](u8 b) { return b != 0; });
      Call(sub_84AA7710, ctx, base, p, 1);
      d.overall = ctx.f1.f64;
      donors[base[p + 52]].push_back(d);
    }
  }
  copied = true;
  u32 sp = ctx.r1.u32;
  ctx.r1.u32 = sp - 768;
  templates = ctx.r1.u32 + 96;
  Store(base, kLeague + 21116, count);
  sub_849E58F8(ctx, base);
  templates = 0;
  ctx.r1.u32 = sp;
  Log("    asked for %u new players, %u not made", count, Word(base, kLeague + 21116));
  Players(base);

  // Who are they, how good are they next to the league, and how many past rookies are on teams?
  static std::vector<bool> made(5000);
  static int calls = 0;
  int by_position[17] = {}, shown = 0;
  double rookie = 0, best = 0, league = 0;
  u32 rookies = 0, rostered = 0, homegrown = 0;
  auto overall = [&](u32 p) { Call(sub_84AA7710, ctx, base, p, 1); return ctx.f1.f64; };
  for (u32 t = 0; t < Word(base, kState + 8); ++t) {
    u32 team = Call(sub_8467D658, ctx, base, t);
    for (u32 k = 0; k < base[team + 197]; ++k) {
      u32 p = Word(base, team + 4 * k), i = (p - table) / 332;
      ++rostered; league += overall(p); homegrown += i < n && made[i];
    }
  }
  for (u32 i = 0; i < n && i < 5000; ++i) {
    u32 p = table + 332 * i;
    if ((base[p + 54] & 20) != 20) continue;
    made[i] = true;
    double o = overall(p);
    ++rookies; rookie += o; best = std::max(best, o);
    if (base[p + 52] < 17) ++by_position[base[p + 52]];
    if (rookies % 60 == 1 && shown++ < 7)
      Log("      rookie %s / %s, position %u, overall %.3f, born %u, number %u", Text(base, Word(base, p)).c_str(),
          Text(base, Word(base, p + 4)).c_str(), base[p + 52], o, Word(base, p + 24) >> 16 & 127, Word(base, p + 32) >> 1 & 127);
  }
  std::string s;
  for (int c : by_position) s += " " + std::to_string(c);
  Log("    REPORT call %d: rookies average %.3f best %.3f, rostered players %u average %.3f, past rookies on teams %u, rookies by position%s",
      ++calls, rookies ? rookie / rookies : 0, best, rostered, rostered ? league / rostered : 0, homegrown, s.c_str());
}

REX_HOOK_RAW(sub_849EA1E8) {  // teams fill their open spots, just after the rookies become free agents
  if (!league) return __imp__sub_849EA1E8(ctx, base);
  // The original fills one whole team at a time in list order, so the first teams get the best rookies
  // every year. First run a draft with the game's own functions: one player a round, worst team first,
  // in the draft order it makes after each season. Then the original fills whatever is left.
  u32 menu = ctx.r3.u32, sp = ctx.r1.u32, n = std::min(Word(base, kState + 8), 24u), picks = 0, rounds = 0;
  ctx.r1.u32 = sp - 256;
  u32 needs = ctx.r1.u32 + 96;
  u32 roster = Word(base, 0x8505D78C + 8), list = Word(base, roster + 20);
  std::string s;
  for (u32 before = ~0u; before != picks && rounds < 54; ++rounds) {
    before = picks;
    for (u32 i = 0; i < n; ++i) {
      u32 index = base[kLeague + 20896 + i], team = Call(sub_8467D658, ctx, base, index);
      if (!rounds) s += " " + std::to_string(index);
      if (Call(sub_849DEA78, ctx, base, team) && !Word(base, kSettings + 536)) continue;  // as the original does
      Call(sub_849E4F20, ctx, base, needs, team);  // spare players at each of 17 positions, negative if short
      double best = 0;
      u32 position = 99;
      for (u32 k = 0, c = std::min(Word(base, list), 1000u); k < c; ++k) {
        u32 p = Word(base, list + 4 + 4 * k), at = base[p + 52];
        if (at >= 17 || i32(Word(base, needs + 4 * at)) >= 0) continue;
        Call(sub_84AA7710, ctx, base, p, 1);
        if (ctx.f1.f64 > best) best = ctx.f1.f64, position = at;
      }
      if (position == 99) continue;
      ctx.r3.u64 = team;
      ctx.r4.u64 = position;
      ctx.r5.u64 = 0xFFFF;
      ctx.r6.u64 = menu;
      sub_849E9C90(ctx, base);  // sign the best free agent at that position
      picks += ctx.r3.u32 != 0;
    }
  }
  ctx.r1.u32 = sp;
  Log("    draft: %u players in %u rounds, order%s", picks, rounds - 1, s.c_str());
  ctx.r3.u64 = menu;
  __imp__sub_849EA1E8(ctx, base);
}

REX_HOOK_RAW(sub_84B00588) {  // add a segment to the show
  if (showing) Log("  segment %08X value %08X at %u", ctx.r5.u32, ctx.r6.u32, ctx.r4.u32);
  __imp__sub_84B00588(ctx, base);
}

REX_HOOK_RAW(sub_84AEE800) {  // the show opens
  __imp__sub_84AEE800(ctx, base);
  if (!showing) return;
  // Its camera covers the whole 1280x720 screen, but the panels were drawn for 640x480, so they come out
  // small. Shrink the camera's view to 480 lines, which makes the panels 1.5 times as big.
  constexpr u32 kCamera = 0x852A7F10;  // the view box is at 560: left, top, near, unused, right, bottom, far, unused
  u32 sp = ctx.r1.u32, box = (sp - 256 + 96) & ~15u;
  std::memcpy(base + box, base + kCamera + 560, 32);
  for (u32 at : {0, 4, 16, 20}) {
    u32 v = Word(base, box + at);
    float f;
    std::memcpy(&f, &v, 4);
    f = f * 480 / 720;
    std::memcpy(&v, &f, 4);
    Store(base, box + at, v);
  }
  ctx.r1.u32 = sp - 256;
  Call(sub_84B13888, ctx, base, kCamera, box);
  ctx.r1.u32 = sp;
}
