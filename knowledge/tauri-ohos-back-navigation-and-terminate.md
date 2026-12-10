---
{
  "schema_version": 1,
  "id": "tauri-ohos-back-navigation-and-terminate",
  "title": "Wire Tauri OHOS back navigation and explicit Ability termination",
  "topic_key": "lifecycle.tauri-ohos-back-navigation-and-terminate",
  "area": "lifecycle",
  "scope": "framework-specific",
  "frameworks": [
    "tauri"
  ],
  "summary": "Configure WebHost.configureBackNavigation in EntryAbility.onCreate so system back closes web dialogs or walks history before backgrounding, and route explicit Tauri quit commands on target_env = ohos to context.terminateSelf() so onDestroy tears down the Rust engine.",
  "when_to_use": "In a Tauri OHOS NativeAbility app, the system back gesture leaves the app immediately instead of closing an open dialog or navigating back, or calling app.exit(0) / std::process::exit(0) fails to tear down the OHOS Ability cleanly (for example when declining a first-launch privacy screen).",
  "applicability": "Experimental Tauri v2 OHOS apps built on @ohos-rs/ability (NativeAbility + WebHost). PC/2in1 and tablet windows still need explicit verification for window close and multi-window lifecycle alongside back navigation.",
  "keywords": [
    "WebHost.configureBackNavigation",
    "moveAbilityToBackground",
    "terminateSelf",
    "NativeAbility",
    "Tauri OHOS",
    "back gesture",
    "desktop_application_quit",
    "target_env = ohos",
    "onDestroy"
  ],
  "related": [
    "tauri-ohos-ability-host",
    "tauri-ohos-plugin-command-registration",
    "ohos-window-close-async-veto"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Wire Tauri OHOS back navigation and explicit Ability termination

## When to use

In a Tauri OHOS NativeAbility app, the system back gesture leaves the app immediately instead of closing an open dialog or navigating back, or calling app.exit(0) / std::process::exit(0) fails to tear down the OHOS Ability cleanly (for example when declining a first-launch privacy screen).

## Recommended approach

Configure WebHost.configureBackNavigation in EntryAbility.onCreate so system back closes web dialogs or walks history before backgrounding, and route explicit Tauri quit commands on target_env = ohos to context.terminateSelf() so onDestroy tears down the Rust engine.

## Implementation steps

1. In EntryAbility.onCreate (before super.onCreate), call WebHost.configureBackNavigation(backScript, onRootBack) from @ohos-rs/ability.
2. Make backScript check for open web dialogs/alertdialogs/menus (dispatching an Escape KeyboardEvent and returning true), then check window.navigation?.canGoBack (calling history.back() and returning true), and return false at the root page.
3. In the onRootBack callback, call this.context.moveAbilityToBackground() with error handling instead of force-killing the process.
4. For explicit exit actions (such as declining a mandatory consent dialog), expose a Tauri command gated by #[cfg(target_env = "ohos")] that invokes an ArkTS bridge command instead of app.exit(0) or std::process::exit(0).
5. Handle that ArkTS bridge command by calling this.context.terminateSelf(), letting EntryAbility.onDestroy stop the Rust engine and clean up resources cleanly.

## Conditions and alternatives

Requires an @ohos-rs/ability revision exporting WebHost.configureBackNavigation and an ArkTS-to-Rust command bridge registered during Ability startup. Keep desktop (app.exit(0)) and Android (std::process::exit(0)) branches separate via cfg gates.

## Common mistakes

Calling std::process::exit(0) from Rust on OHOS and skipping EntryAbility.onDestroy engine teardown. Letting system back exit the app while a modal dialog or secondary frontend route is open.

## Check it works

Open a modal dialog and trigger system back (expect dialog dismissal), navigate to a subpage and trigger back (expect history.back), trigger back on the root page (expect backgrounding), and invoke the quit command (expect clean onDestroy teardown and exit).
