---
{
  "schema_version": 1,
  "id": "kmp-ohos-kba-clang-xcode-target-conditionals-shim",
  "title": "Shim Xcode TargetConditionals.h for KMP OHOS fork iOS cinterop builds",
  "topic_key": "build.kmp-ohos-kba-clang-xcode-target-conditionals-shim",
  "area": "build",
  "scope": "framework-specific",
  "frameworks": [
    "kotlin-multiplatform"
  ],
  "summary": "When building a KMP library with an OHOS Kotlin/Native fork (such as KBA 2.0.21) on macOS with Xcode 26+, generate a filtered copy of TargetConditionals.h without the kernelkit check and pass -I<shimDir> to iOS cinterop tasks.",
  "when_to_use": "A KMP project using the OHOS Kotlin/Native fork fails iOS cinterop compilation on macOS with Xcode 26+ due to #error inside TargetConditionals.h, because the fork's older bundled clang mis-evaluates __is_target_environment(kernelkit) and does not support -fdefine-target-os-macros.",
  "applicability": "macOS developer/CI hosts building multi-target KMP libraries (ohosArm64 + ios*) under an OHOS Kotlin/Native fork whose bundled LLVM/clang predates Xcode 26 SDK headers. Affects the macOS build host only; ohosArm64 compilation is unchanged.",
  "keywords": [
    "KBA 2.0.21",
    "TargetConditionals.h",
    "kernelkit",
    "__is_target_environment",
    "cinterop",
    "Xcode 26",
    "build.ohos.gradle.kts",
    "compilerOpts",
    "-fdefine-target-os-macros",
    "Kotlin/Native"
  ],
  "related": [
    "kmp-ohos-sqlite-cinterop",
    "kmp-ohos-dependency-and-renderer"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Shim Xcode TargetConditionals.h for KMP OHOS fork iOS cinterop builds

## When to use

A KMP project using the OHOS Kotlin/Native fork fails iOS cinterop compilation on macOS with Xcode 26+ due to #error inside TargetConditionals.h, because the fork's older bundled clang mis-evaluates __is_target_environment(kernelkit) and does not support -fdefine-target-os-macros.

## Recommended approach

When building a KMP library with an OHOS Kotlin/Native fork (such as KBA 2.0.21) on macOS with Xcode 26+, generate a filtered copy of TargetConditionals.h without the kernelkit check and pass -I<shimDir> to iOS cinterop tasks.

## Implementation steps

1. Register a macOS-only Gradle task (onlyIf os.name starts with Mac) that runs xcrun --sdk iphoneos --show-sdk-path to locate the active SDK's usr/include/TargetConditionals.h.
2. Strip only the `#if defined(__is_target_environment) && defined(__has_extension)` / `__is_target_environment(kernelkit)` `#error` block and write the resulting header into a Gradle build-directory shim folder (leaving older Xcode headers unchanged when the pattern is absent).
3. In the OHOS Gradle build script's cinterop configuration, append compilerOpts("-I${shimDir.absolutePath}") only when target.name.startsWith("ios"), and wire the cinterop tasks to depend on the shim generator task.
4. Do not apply the shim to ohosArm64 or Android targets, and remove the shim once migrating to a Kotlin/Native OHOS toolchain whose bundled clang supports the newer Apple SDK headers.

## Conditions and alternatives

Keep the regex narrow so it strips only the kernelkit #error block and falls back to an exact copy on older Xcode versions. Upgrading to a newer Kotlin/Native OHOS toolchain (such as 2.4.21-KBA if its clang supports the SDK) removes the need for this shim.

## Common mistakes

Editing the system Xcode SDK headers in place. Applying the iOS include path to ohosArm64 targets. Passing -fdefine-target-os-macros to an older KBA clang that rejects the flag.

## Check it works

Run the OHOS Gradle build's iOS cinterop and ohosArm64 compile tasks on macOS with Xcode 26+ (and verify the task produces an identical header copy on older Xcode); confirm both ios* and ohosArm64 artifacts build cleanly.
