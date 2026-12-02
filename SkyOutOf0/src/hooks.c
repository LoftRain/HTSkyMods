#include "includes/htmodloader.h"
#include "aliases.h"
#include "outof0.h"

// ----------------------------------------------------------------------------
// Sky's built-in frame limiter.
//
// Verified against Sky PC 0.35.2.426499 and 0.35.6.433304.  The limiter keeps
// its requested frame rate in a field of its own object and derives the
// effective rate from the display refresh rate:
//   - below 200 Hz it uses the display rate directly,
//   - 200..299 Hz it halves it,
//   - 300 Hz and above it divides it by three (capped at 400/3).
// That means a 240 Hz panel is limited to 120 FPS no matter what quality
// setting is used.
//
// Object layout used by the limiter in both builds:
//   +0x4A8  display refresh rate
//   +0x4AC  requested frame rate (the limiter's target)
//
// We make two changes:
//   1. Patch the short branch that selects the display-derived rate so the
//      engine always uses the requested target rate instead.
//   2. Hook the limiter to temporarily replace the requested rate with the
//      value selected in the mod UI.
// ----------------------------------------------------------------------------

// Object fields used by the limiter.
#define OZ_OFF_LIMITER_DISPLAY_HZ 0x4A8
#define OZ_OFF_LIMITER_TARGET_FPS 0x4AC

// `mov eax, dword ptr [rsi + offset]` as a byte pattern.
#define OZ_LOAD_DWORD_RSI(offset) \
  0x8B, 0x86, \
  ((offset) & 0xFF), (((offset) >> 8) & 0xFF), \
  (((offset) >> 16) & 0xFF), (((offset) >> 24) & 0xFF)

// Sky 0.35.6.433304: limiter at RVA 0x1B43A20, branch at +0xBA.
static const HTAsmSig sig_FrameLimiter = {
  .sig =
    "55 56 48 83 EC 58 48 8D 6C 24 50 C5 F9 29 75 F0 48 89 CE "
    "48 8B 49 40 48 8D 55 E8 4C 8D 45 EC E8 ? ? ? ? 84 C0 74 52 "
    "8B 86 40 05 00 00",
  .indirect = HT_SCAN_DIRECT,
  .offset = 0
};

static HTAsmFunction sfn_FrameLimiter = {
  .name = "Sky::FrameLimiter",
  .detour = NULL,
  .fn = NULL,
  .origin = NULL
};

static const u08 ozTargetLoad[6] = {
  OZ_LOAD_DWORD_RSI(OZ_OFF_LIMITER_TARGET_FPS)
};

static const u08 ozDisplayLoad[6] = {
  OZ_LOAD_DWORD_RSI(OZ_OFF_LIMITER_DISPLAY_HZ)
};

typedef void (__fastcall *PFN_FrameLimiter)(
  void *self);

static u08 OzBytesEqual(
  const u08 *a,
  const u08 *b,
  u32 count
) {
  u32 i;

  for (i = 0; i < count; i++)
    if (a[i] != b[i])
      return 0;
  return 1;
}

static void __fastcall hook_FrameLimiter(
  void *self
) {
  i32 oldTarget = 0;
  i32 target;

  if (self) {
    oldTarget = *(i32 *)((u08 *)self + OZ_OFF_LIMITER_TARGET_FPS);

    target = gFpsLimit;
    if (target >= 1000)
      // "No Limit" in the UI.
      target = 100000;
    if (target < 15)
      target = 15;

    *(i32 *)((u08 *)self + OZ_OFF_LIMITER_TARGET_FPS) = target;
  }

  ((PFN_FrameLimiter)sfn_FrameLimiter.origin)(self);

  if (self)
    *(i32 *)((u08 *)self + OZ_OFF_LIMITER_TARGET_FPS) = oldTarget;
}

// Replace the display-rate selection branch with an unconditional branch to
// the "use requested target rate" path.  The branch is identified by its
// context: it follows the load of the requested rate, its fall-through path
// loads the display refresh rate, and its target converts the requested rate
// to double.
static u08 OzPatchLimiterBranch(
  void *fn
) {
  u08 *code = (u08 *)fn;
  DWORD oldProtect, tmpProtect;
  i32 i, j;

  for (i = 0; i < 0x200; i++) {
    i08 rel;
    u08 *target;
    u08 foundLoad = 0;

    if (code[i] != 0x77)
      // JA rel8
      continue;

    rel = (i08)code[i + 1];
    target = code + i + 2 + rel;
    if (
      target <= code + i + 2
      || target >= code + 0x300)
      continue;

    // The fall-through path starts with the display refresh rate load.
    if (!OzBytesEqual(code + i + 2, ozDisplayLoad, 6))
      continue;

    // The target path starts with VCVTSI2SD.
    if (target[0] != 0xC5 || target[2] != 0x2A)
      continue;

    // The branch must be preceded by the requested rate load.
    for (j = i - 16; j < i; j++) {
      if (j >= 0 && OzBytesEqual(code + j, ozTargetLoad, 6)) {
        foundLoad = 1;
        break;
      }
    }
    if (!foundLoad)
      continue;

    if (!VirtualProtect(code + i, 2, PAGE_EXECUTE_READWRITE, &oldProtect))
      return 0;

    // JA -> JMP, keeping the original relative offset.
    code[i] = 0xEB;
    VirtualProtect(code + i, 2, oldProtect, &tmpProtect);
    FlushInstructionCache(GetCurrentProcess(), code + i, 2);

    HTTellRaw(
      "[Out of 0] Frame limiter branch patched at +0x%X.\n",
      (u32)i);
    return 1;
  }

  return 0;
}

void OzInstallAllHooks() {
  if (!HTSigScanFunc(
    &sig_FrameLimiter,
    &sfn_FrameLimiter)
    || !sfn_FrameLimiter.fn) {
    HTTellRaw(
      "[Out of 0] Unsupported Sky build: frame limiter not found.\n");
    return;
  }

  HTTellRaw(
    "[Out of 0] Frame limiter found at 0x%p.\n",
    sfn_FrameLimiter.fn);

  sfn_FrameLimiter.detour = (void *)hook_FrameLimiter;
  if (HTAsmHookCreate(
    hModuleDll,
    &sfn_FrameLimiter) != HT_SUCCESS) {
    HTTellRaw(
      "[Out of 0] Failed to hook the frame limiter.\n");
    return;
  }

  if (!OzPatchLimiterBranch(sfn_FrameLimiter.fn)) {
    HTTellRaw("[Out of 0] Failed to patch the frame limiter.\n");
    return;
  }

  if (HTAsmHookEnable(
    hModuleDll,
    sfn_FrameLimiter.fn) != HT_SUCCESS) {
    HTTellRaw("[Out of 0] Failed to enable the frame limiter hook.\n");
    return;
  }

  HTTellRaw("[Out of 0] Frame limiter hook enabled.\n");
}
