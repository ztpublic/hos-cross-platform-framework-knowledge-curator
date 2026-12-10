---
{
  "schema_version": 1,
  "id": "electron-ohos-runtime-system-locale",
  "title": "Track live OHOS system language changes in Electron via ArkTS bridge",
  "topic_key": "localization.electron-ohos-runtime-system-locale",
  "area": "localization",
  "scope": "framework-specific",
  "frameworks": [
    "electron"
  ],
  "summary": "Bind i18n.System.getSystemLocale() in the ArkTS host, poll it from Electron main through systemPreferences.callArkTSFunction on window focus and a periodic timer, and broadcast locale updates to windows and tray.",
  "when_to_use": "Changing the system language in HarmonyOS Settings does not update a running Electron app: app.getLocale() remains fixed at the launch locale, leaving window titles, tray tooltips and automatic-language UI stale until restart.",
  "applicability": "Electron OHOS PC/tablet hosts whose runtime exposes systemPreferences.callArkTSFunction and JsBindingUtils.bindFunction. Requires normalizing HarmonyOS script subtags (such as zh-Hans-CN -> zh-CN) for web/Electron consumers.",
  "keywords": [
    "app.getLocale",
    "i18n.System.getSystemLocale",
    "@kit.LocalizationKit",
    "callArkTSFunction",
    "JsBindingUtils",
    "systemLanguage",
    "OhosI18nAdapter",
    "follow system language",
    "runtime locale",
    "Electron"
  ],
  "related": [
    "electron-ohos-arkts-call-bridge",
    "electron-ohos-statusbar-openurl"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Track live OHOS system language changes in Electron via ArkTS bridge

## When to use

Changing the system language in HarmonyOS Settings does not update a running Electron app: app.getLocale() remains fixed at the launch locale, leaving window titles, tray tooltips and automatic-language UI stale until restart.

## Recommended approach

Bind i18n.System.getSystemLocale() in the ArkTS host, poll it from Electron main through systemPreferences.callArkTSFunction on window focus and a periodic timer, and broadcast locale updates to windows and tray.

## Implementation steps

1. In the ArkTS web_engine host, bind a synchronous function (for example HarmonyLocale.GetSystemLocale) via JsBindingUtils.bindFunction inside JsBindingMethod.bind() that returns i18n.System.getSystemLocale() from @kit.LocalizationKit (catching errors to return '').
2. In Electron main, check process.platform === 'openharmony' and typeof systemPreferences.callArkTSFunction === 'function' before enabling live locale tracking.
3. Query the bound function with systemPreferences.callArkTSFunction('HarmonyLocale.GetSystemLocale', 'string', []), falling back to built-in OhosI18nAdapter.GetLocaleLang and getLocaleRegion if needed.
4. Normalize returned tags by dropping script subtags (for example converting 'zh-Hans-CN' or 'en-Latn-US' into 'zh-CN' / 'en-US') and compare against the cached locale.
5. Trigger the check on startup, on app 'browser-window-focus' (returning from Settings), and on a guarded periodic timer (for example 5 s, cleared on 'will-quit', using a busy flag to prevent overlapping async polls).
6. When the locale changes, update BrowserWindow titles and tray tooltips, send a 'systemLanguage' IPC event to live renderers set to Automatic language, and pass the latest cached locale when creating new windows.

## Conditions and alternatives

Avoid logging inside the polled ArkTS binding to keep hilog clean. Remember that switching a renderer's UI language in place requires the frontend's Automatic language mode to handle the incoming IPC message without reverting to English.

## Common mistakes

Relying on app.getLocale() after startup to detect OS language switches. Passing 'zh-Hans-CN' directly to matchers expecting 'zh-CN'. Forgetting to clear the polling interval on will-quit or allowing overlapping calls without a busy guard.

## Check it works

Launch the app with language set to Automatic, open HarmonyOS Settings and switch between Chinese and English while the app stays running, refocus the app, and confirm existing window captions, tray tooltip, renderer UI and newly created windows switch to the new language without restarting.
