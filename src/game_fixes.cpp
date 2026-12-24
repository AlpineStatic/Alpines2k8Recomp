// Fixes for All-Pro Football 2K8 (title 54540807, media 7744078F, default.xex 0.0.0.2).
// Every address here belongs to that executable revision only.

#include <cstring>

#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

// The two words between the end of sub_84BE9B20 (0x84BE9D00) and the entry point (0x84BE9D08) are
// padding that nothing calls. ReXGlue 0.13.1's gap fill registers the second word as a function,
// because it decodes as a load, and that function falls through into the entry point. codegen
// names the entry point xstart but emits the fall-through as a call to sub_84BE9D08, a symbol
// that does not exist, so the program does not link. Giving that name to the entry point is what
// a fall-through would do on the console.
REX_EXTERN(xstart);
REX_HOOK_RAW(sub_84BE9D08) {
  xstart(ctx, base);
}

// The playoff bracket flashes the name of your own team: sub_84A50830 turns the "hide the name" word at
// 0x852150E8 on and off every 0.2 seconds, and sub_84A509A8 draws the name with no color while it is on.
// Turning it off after each step keeps the name on.
REX_EXTERN(__imp__sub_84A50830);
REX_HOOK_RAW(sub_84A50830) {
  __imp__sub_84A50830(ctx, base);
  std::memset(base + 0x852150E8, 0, 4);
}
