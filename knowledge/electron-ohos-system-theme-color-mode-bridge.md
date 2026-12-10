---
{
  "schema_version": 1,
  "id": "electron-ohos-system-theme-color-mode-bridge",
  "title": "Bridge OHOS ColorMode into Electron nativeTheme when system theme fails",
  "topic_key": "theming.electron-ohos-system-theme-color-mode-bridge",
  "area": "theming",
  "scope": "framework-specific",
  "frameworks": [
    "electron"
  ],
  "summary": "Write ConfigurationConstant.ColorMode from ArkTS NativeThemeAdapter to a sandbox JSON file, and intercept nativeTheme.themeSource in Electron main to resolve 'system' to explicit 'dark' or 'light' while watching the file.",
  "when_to_use": "An OHOS Electron app stays stuck in light theme when HarmonyOS is set to dark mode, with renderer prefers-color-scheme media queries always evaluating false and nativeTheme.themeSource = 'system' not following OS changes.",
  "applicability": "OHOS Electron hosts (observed on Electron 40 / Chromium 144) where Chromium's built-in prefers-color-scheme does not track HarmonyOS ColorMode. PC/tablet window theme switching relies on ArkTS receiving configuration updates.",
  "keywords": [
    "nativeTheme",
    "themeSource",
    "prefers-color-scheme",
    "ConfigurationConstant.ColorMode",
    "NativeThemeAdapter",
    "dark mode",
    "system-color-mode.json",
    "fs.watchFile",
    "Electron 40"
  ],
  "related": [
    "electron-ohos-runtime-system-locale",
    "electron-ohos-platform-capability-gates"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Bridge OHOS ColorMode into Electron nativeTheme when system theme fails

## When to use

An OHOS Electron app stays stuck in light theme when HarmonyOS is set to dark mode, with renderer prefers-color-scheme media queries always evaluating false and nativeTheme.themeSource = 'system' not following OS changes.

## Recommended approach

Write ConfigurationConstant.ColorMode from ArkTS NativeThemeAdapter to a sandbox JSON file, and intercept nativeTheme.themeSource in Electron main to resolve 'system' to explicit 'dark' or 'light' while watching the file.

## Implementation steps

1. In the ArkTS NativeThemeAdapter.setSystemNativeTheme(colorMode), after forwarding to nativeContext.SetThemeSource, atomically write and fsync { colorMode, updatedAt } to context.filesDir + '/system-color-mode.json' (where DARK=0, LIGHT=1, NOT_SET=-1).
2. In Electron main startup (before app code sets nativeTheme.themeSource), probe both candidate paths because Node and ArkTS sandbox views can differ (for example /data/storage/el2/base/files/system-color-mode.json and /data/storage/el2/base/haps/<module>/files/system-color-mode.json).
3. Wrap the nativeTheme.themeSource property descriptor so storing 'system' records the app's requested mode while applying the resolved 'dark' or 'light' value read from the bridge file.
4. Watch the candidate bridge file(s) (for example fs.watchFile with a ~1.5 s interval) and reapply the resolved theme whenever the app's requested mode is still 'system'.

## Conditions and alternatives

Prefer native Chromium/Electron dark-mode propagation if a newer OHOS Electron runtime fixes it natively. If a custom ArkTS call bridge (callArkTSFunction) is available, you can also query colorMode via IPC instead of polling a file, though file bridging works even before JS bindings initialize.

## Common mistakes

Assuming Node sees ArkTS context.filesDir under /data/storage/el2/base/haps/<module>/files without checking /data/storage/el2/base/files. Overwriting explicit user choices ('dark' or 'light') when the OS theme changes instead of tracking the last requested mode separately.

## Check it works

Cold-start the app with HarmonyOS in dark mode and app theme set to Auto/System; confirm renderer prefers-color-scheme matches dark. Switch OS theme between dark and light while running and confirm Auto follows while explicit Light/Dark overrides remain sticky.
