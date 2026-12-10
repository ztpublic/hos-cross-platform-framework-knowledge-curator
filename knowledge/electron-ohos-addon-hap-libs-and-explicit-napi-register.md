---
{
  "schema_version": 1,
  "id": "electron-ohos-addon-hap-libs-and-explicit-napi-register",
  "title": "Stage OH Electron .node addons in HAP libs/ with napi_register_module_v1",
  "topic_key": "native-addon.electron-ohos-addon-hap-libs-and-explicit-napi-register",
  "area": "native-addon",
  "scope": "framework-specific",
  "frameworks": [
    "electron"
  ],
  "summary": "Place native .node addons under HAP libs/arm64-v8a (loaded from /data/storage/el1/bundle/libs/arm64/), export napi_register_module_v1 explicitly, and unlock per-process JIT with a minimal prctl(PR_SET_JITFORT) addon that avoids missing libc symbols.",
  "when_to_use": "Loading a .node addon from resfile/ or el2 cache fails with ERR_DLOPEN_FAILED: No error information on OHOS Electron 40+, or NAPI_MODULE addons fail with 'Module did not self-register', or child Node processes stay jitless.",
  "applicability": "OHOS Electron runtimes (specifically observed on Electron 40.1 / Node 24 where linker namespace policy restricts dlopen to HAP libs/ and libc omits symbols like forkpty or prctl in appspawn children). PC/tablet Electron apps using native addons or per-process JIT.",
  "keywords": [
    "napi_register_module_v1",
    "Module did not self-register",
    "ERR_DLOPEN_FAILED",
    "libs/arm64-v8a",
    "/data/storage/el1/bundle/libs/arm64",
    "PR_SET_JITFORT",
    "0x6a6974",
    "prctl",
    "Electron 40",
    "jit-unlock"
  ],
  "related": [
    "electron-ohos-native-addon-abi",
    "electron-ohos-runtime-and-jit",
    "native-code-load-location",
    "ohos-codesign-kernel-permissions-non-bypass"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Stage OH Electron .node addons in HAP libs/ with napi_register_module_v1

## When to use

Loading a .node addon from resfile/ or el2 cache fails with ERR_DLOPEN_FAILED: No error information on OHOS Electron 40+, or NAPI_MODULE addons fail with 'Module did not self-register', or child Node processes stay jitless.

## Recommended approach

Place native .node addons under HAP libs/arm64-v8a (loaded from /data/storage/el1/bundle/libs/arm64/), export napi_register_module_v1 explicitly, and unlock per-process JIT with a minimal prctl(PR_SET_JITFORT) addon that avoids missing libc symbols.

## Implementation steps

1. Build AArch64 OH .node addons against the runtime's Node/NAPI headers and libshim.a (-DHIDE_NAPI_AND_UV, -static-libstdc++) and export extern "C" napi_value napi_register_module_v1(napi_env, napi_value) explicitly rather than relying on constructor-based NAPI_MODULE registration.
2. Package every required .node addon inside the HAP module's libs/arm64-v8a/ directory (not only under resfile/resources/app/ or el2 cache).
3. Resolve addons from /data/storage/el1/bundle/libs/arm64/<name>.node first before any resfile fallback, because the Electron 40 app linker namespace rejects dlopen from resfile/ and el2 even for zero-dependency addons.
4. If main or child Node processes need JIT unlocked separately (per-process prctl(PR_SET_JITFORT = 0x6a6974, 0, 0, 0, 0)), isolate that call in a tiny dedicated addon instead of coupling it to heavy addons (such as SQLite/PTY) whose NEEDED symbols may break across Electron upgrades.
5. Where the appspawn linker namespace omits libc's prctl symbol (causing opaque dlopen failure), invoke AArch64 syscall 167 (PRCTL) directly or verify undefined symbols with llvm-nm -u / llvm-objdump -p.

## Conditions and alternatives

Per-process PR_SET_JITFORT still requires ALLOW_WRITABLE_CODE_MEMORY in both module.json5 and the signing profile; renderer processes started with --jitless by libadapter remain separate. Note that Electron 40 (Node 24) includes built-in node:sqlite, fs.promises.glob and node:sea, eliminating older custom SQLite/glob addons.

## Common mistakes

Copying a .node file into resfile/ or el2 cache and diagnosing ERR_DLOPEN_FAILED as an ABI mismatch. Relying on NAPI_MODULE(...) constructor registration on OHOS Electron. Bundling JIT unlock inside an addon that also pulls forkpty/openpty from libc.

## Check it works

Inspect each .node with llvm-objdump -p (NEEDED) and llvm-nm -D (confirm napi_register_module_v1 is exported); require the addon from /data/storage/el1/bundle/libs/arm64/ in main and child Node processes and confirm enableJIT() returns 0.
