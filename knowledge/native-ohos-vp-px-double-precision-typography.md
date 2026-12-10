---
{
  "schema_version": 1,
  "id": "native-ohos-vp-px-double-precision-typography",
  "title": "Keep OH vp/px alignment in double precision and ceil typography size",
  "topic_key": "rendering.native-ohos-vp-px-double-precision-typography",
  "area": "rendering",
  "scope": "common",
  "frameworks": [],
  "summary": "Compute vp2px, Px2Vp and fp2px edge alignment in double precision before converting final frame rects to float, and ceil OH_Drawing_Typography width and height measurements to prevent sub-pixel truncation and unintended line wrapping.",
  "when_to_use": "Single-line or centered text wraps unexpectedly or clips by 1 pixel on non-integer OH display densities because float vp↔px round-trips shrink widths (e.g. 32 vp -> 31.999996 vp) or measured typography dimensions are not rounded up.",
  "applicability": "Native C++ OH renderers converting between vp/fp and physical pixels and measuring text with OH_Drawing_Typography across fractional PC/tablet/phone display scales (e.g. 1.25x, 1.5x, 2.25x, 3.25x).",
  "keywords": [
    "vp2px",
    "Px2Vp",
    "fp2px",
    "double precision",
    "sub-pixel",
    "OH_Drawing_TypographyGetHeight",
    "OH_Drawing_TypographyGetLongestLine",
    "std::ceil",
    "unexpected text wrap",
    "DPI rounding"
  ],
  "related": [
    "arkui-density-and-inset-layout",
    "native-custom-text-app-font-scale-cap"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Keep OH vp/px alignment in double precision and ceil typography size

## When to use

Single-line or centered text wraps unexpectedly or clips by 1 pixel on non-integer OH display densities because float vp↔px round-trips shrink widths (e.g. 32 vp -> 31.999996 vp) or measured typography dimensions are not rounded up.

## Recommended approach

Compute vp2px, Px2Vp and fp2px edge alignment in double precision before converting final frame rects to float, and ceil OH_Drawing_Typography width and height measurements to prevent sub-pixel truncation and unintended line wrapping.

## Implementation steps

1. Store the vp-to-px density scale factor (vp2px_) as double rather than float.
2. Provide double overloads for vp2px(double), Px2Vp(double) and fp2px(double) (casting float overloads through double internally), and fix any local variables accidentally typed as bool or narrow int when storing pixel font sizes.
3. Align layout edges (left, top, right = left + width, bottom = top + height) in double precision via Px2Vp(std::round(vp2px(edge))), then compute width = right - left and height = bottom - top before narrowing the final frame rect to float.
4. After OH_Drawing_TypographyLayout, apply std::ceil to OH_Drawing_TypographyGetHeight and to the clamped OH_Drawing_TypographyGetLongestLine before dividing by dpi back into vp.

## Conditions and alternatives

Rounding edges rather than width independently avoids 1-pixel gaps between adjacent siblings while preventing negative drift. Verify overload resolution when callers pass uint32_t font sizes to fp2px (cast explicitly to double).

## Common mistakes

Computing width as float right - left after float vp2px/Px2Vp round-trips. Passing integer font sizes to overloaded float/double fp2px without an explicit cast. Truncating fractional OH_Drawing_TypographyGetHeight or longest-line widths before converting back to vp.

## Check it works

Render tight single-line centered labels (such as button captions) and adjacent bordered tiles across fractional display scales (1.25x, 1.5x, 2.25x, 3.25x); verify no spurious wrapping and no 1-pixel seams.
