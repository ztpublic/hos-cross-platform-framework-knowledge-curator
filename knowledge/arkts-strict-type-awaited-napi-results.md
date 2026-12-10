---
{
  "schema_version": 1,
  "id": "arkts-strict-type-awaited-napi-results",
  "title": "Annotate awaited untyped NAPI results for strict ArkTS hosts",
  "topic_key": "native-bridge.arkts-strict-type-awaited-napi-results",
  "area": "native-bridge",
  "scope": "common",
  "frameworks": [],
  "summary": "Add explicit ArkTS types to local variables receiving awaited calls into untyped NAPI modules so downstream hosts with strict ArkTS checking do not fail with arkts-no-any-unknown.",
  "when_to_use": "A plugin or native bridge compiles in a relaxed test app, but downstream OH host builds fail with arkts-no-any-unknown on lines like const id = await nativeModule.createAsync(...).",
  "applicability": "Any ArkTS HAR/plugin wrapping a C/C++/Rust NAPI shared library (lib*.so) consumed by Flutter, RNOH, Qt, KMP or native OH PC/mobile hosts with strict ArkTS compiler rules enabled.",
  "keywords": [
    "arkts-no-any-unknown",
    "strict ArkTS",
    "NAPI",
    "await",
    "type annotation",
    "HAR",
    "d.ts",
    "inferred any"
  ],
  "related": [
    "native-registration-and-handler-coverage",
    "typed-channel-payload-extraction"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Annotate awaited untyped NAPI results for strict ArkTS hosts

## When to use

A plugin or native bridge compiles in a relaxed test app, but downstream OH host builds fail with arkts-no-any-unknown on lines like const id = await nativeModule.createAsync(...).

## Recommended approach

Add explicit ArkTS types to local variables receiving awaited calls into untyped NAPI modules so downstream hosts with strict ArkTS checking do not fail with arkts-no-any-unknown.

## Implementation steps

1. Inspect every import of a native .so module in ArkTS files and verify whether its TypeScript declaration (.d.ts) specifies concrete Promise<T> return types.
2. Explicitly annotate every local variable capturing an awaited native call (for example const playerId: number = await ..., const status: number = await ..., const raw: string = await ...).
3. Avoid relying on implicit inference from untyped or any-typed NAPI imports, especially in published HAR packages whose consumers may enforce stricter ArkTS lint/compile settings than the library's own example.
4. Validate the published HAR against a host project with strict ArkTS checking enabled before releasing.

## Conditions and alternatives

Providing an accurate index.d.ts alongside the .so is also recommended, but explicit variable annotations prevent regressions even when a consumer resolves the native module without full declaration metadata.

## Common mistakes

Testing a plugin HAR only inside its own workspace where strict ArkTS rules are relaxed. Annotating synchronous NAPI calls while leaving async/await call sites implicitly typed.

## Check it works

Build a consumer OH application with strict ArkTS rules enabled depending on the packed HAR; confirm zero arkts-no-any-unknown diagnostics at native await boundaries.
