---
{
  "schema_version": 1,
  "id": "tauri-ohos-appgallery-template-label-and-icon",
  "title": "Patch Tauri OHOS template launcher labels and opaque layered icons for AppGallery",
  "topic_key": "packaging.tauri-ohos-appgallery-template-label-and-icon",
  "area": "packaging",
  "scope": "framework-specific",
  "frameworks": [
    "tauri"
  ],
  "summary": "After cargo tauri ohos init, synchronize EntryAbility_label/desc and module_desc from AppScope app_name, replace the template layered-icon background with an opaque asset, and sign the separate .app bundle with hap-sign-tool.jar.",
  "when_to_use": "A Tauri OHOS build shows 'label' as the launcher entry name, displays the template's blue icon background, or fails AppGallery Connect checks for transparent icons, label mismatch, or unsigned direct HAP artifacts.",
  "applicability": "Tauri v2 OHOS projects generating a fresh HarmonyOS project via cargo tauri ohos init in CI or local builds, targeting AppGallery Connect distribution for PC/2in1, tablet or phone.",
  "keywords": [
    "cargo tauri ohos init",
    "EntryAbility_label",
    "AppScope",
    "app_name",
    "background.png",
    "opaque icon",
    "AppGallery",
    "hap-sign-tool.jar",
    ".app bundle",
    "layered icon"
  ],
  "related": [
    "tauri-ohos-ability-host",
    "tauri-ohos-explicit-config-overlay",
    "tauri-ohos-dependency-cohort"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Patch Tauri OHOS template launcher labels and opaque layered icons for AppGallery

## When to use

A Tauri OHOS build shows 'label' as the launcher entry name, displays the template's blue icon background, or fails AppGallery Connect checks for transparent icons, label mismatch, or unsigned direct HAP artifacts.

## Recommended approach

After cargo tauri ohos init, synchronize EntryAbility_label/desc and module_desc from AppScope app_name, replace the template layered-icon background with an opaque asset, and sign the separate .app bundle with hap-sign-tool.jar.

## Implementation steps

1. Run a post-init configuration step right after cargo tauri ohos init so regenerated template files are always normalized deterministically.
2. Read app_name from AppScope/resources/base/element/string.json and update EntryAbility_label, EntryAbility_desc and module_desc in entry/src/main/resources/base/element/string.json to match the store listing name instead of leaving the template placeholder 'label'.
3. Copy an opaque icon background into both AppScope/resources/base/media/background.png and entry/src/main/resources/base/media/background.png, and prepare a matching 1024x1024 opaque store icon because AppGallery Connect rejects transparent icons.
4. Assemble an AppGallery .app bundle separately from unsigned direct-distribution HAPs, and sign and verify both .app and test .hap outputs using the SDK hap-sign-tool.jar (keeping DevEco's sibling material/ directory when using encrypted Hvigor signing passwords).
5. If automating uploads via AppGallery Connect Publishing API, authenticate with a developer-level service account (PS256 JWT); project-level credentials are rejected by the Publishing API.

## Conditions and alternatives

Exact template string keys depend on the pinned Tauri OHOS CLI template revision. Publishing API credential rules apply to HarmonyOS AppGallery Connect automation regardless of UI framework.

## Common mistakes

Editing generated EntryAbility_label once by hand and losing the change on the next cargo tauri ohos init. Uploading an unsigned release HAP instead of a release-signed .app bundle. Shipping transparent PNGs in layered or AppGallery icons.

## Check it works

Run cargo tauri ohos init followed by the configuration script, inspect entry/src/main/resources/base/element/string.json and layered icon assets, verify signed .app/.hap outputs with hap-sign-tool.jar, and check the installed launcher icon and label on device.
