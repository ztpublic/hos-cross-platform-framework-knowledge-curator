---
{
  "schema_version": 1,
  "id": "native-wgpu-paged-overlay-atlas-limit",
  "title": "Split wgpu overlay alpha atlases within max_texture_dimension_2d",
  "topic_key": "rendering.native-wgpu-paged-overlay-atlas-limit",
  "area": "rendering",
  "scope": "common",
  "frameworks": [],
  "summary": "Pack per-frame subtitle or overlay bitmaps across multiple wgpu textures each bounded by device.limits().max_texture_dimension_2d in both width and height, and skip single bitmaps exceeding that limit instead of panicking in create_texture.",
  "when_to_use": "Heavily styled ASS subtitles or dense overlay frames panic the wgpu render thread inside create_texture because laying all bitmaps side-by-side in one texture exceeds the GPU's max_texture_dimension_2d.",
  "applicability": "Rust wgpu native renderers used on OpenHarmony (especially GLES/Vulkan backends where max_texture_dimension_2d can be 4096-16384) as well as Linux/Android/Windows wgpu targets. Failure was originally reported on radv/Metal/D3D11 and explicitly fixed for the shared wgpu backend including OpenHarmony.",
  "keywords": [
    "wgpu",
    "max_texture_dimension_2d",
    "create_texture",
    "subtitle atlas",
    "alpha atlas",
    "libass",
    "ASS subtitles",
    "texture size panic",
    "GLES"
  ],
  "related": [
    "native-wgpu-gles-adapter-limits",
    "qt6-ohos-subtitle-overlay"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Split wgpu overlay alpha atlases within max_texture_dimension_2d

## When to use

Heavily styled ASS subtitles or dense overlay frames panic the wgpu render thread inside create_texture because laying all bitmaps side-by-side in one texture exceeds the GPU's max_texture_dimension_2d.

## Recommended approach

Pack per-frame subtitle or overlay bitmaps across multiple wgpu textures each bounded by device.limits().max_texture_dimension_2d in both width and height, and skip single bitmaps exceeding that limit instead of panicking in create_texture.

## Implementation steps

1. Query const maxDimension = device.limits().max_texture_dimension_2d as usize before packing a frame's overlay/subtitle bitmaps.
2. Iterate bitmaps in original draw order, ignoring zero-width or zero-height bitmaps and dropping any single bitmap whose width or height alone exceeds maxDimension (logging or tolerating the drop rather than crashing playback).
3. Start a new atlas page whenever appending the next bitmap would make the current page's width exceed maxDimension, recording per-page height as the maximum bitmap height in that page.
4. Upload each page to its own R8 (or overlay) texture and emit draw calls referencing each bitmap's page index and UV rect while preserving original painter's order.

## Conditions and alternatives

Row-per-page packing prevents width/height overflow simply; for high-density overlays where many textures hurt batching, add 2D shelf packing with 1-texel gutters and viewport cropping while still enforcing max_texture_dimension_2d per page.

## Common mistakes

Packing every bitmap of a frame into one horizontal strip without checking max_texture_dimension_2d. Checking only width while forgetting single tall bitmaps can still exceed max_texture_dimension_2d in height. Hardcoding 16384 instead of reading device.limits().max_texture_dimension_2d (GLES adapters may expose 4096 or 8192).

## Check it works

Unit-test the page packer with bitmaps whose combined width exceeds max_texture_dimension_2d and with a single oversized-width and oversized-height bitmap; play heavily styled ASS subtitles on OH wgpu and verify zero create_texture panics and intact draw order.
