---
{
  "schema_version": 1,
  "id": "ohos-codesign-kernel-permissions-non-bypass",
  "title": "Do not rely on kernel permissions to bypass OH ELF code signing",
  "topic_key": "security.ohos-codesign-kernel-permissions-non-bypass",
  "area": "security",
  "scope": "common",
  "frameworks": [],
  "summary": "Sign self-built .so, .node and standalone ELF binaries through the platform signing workflow and stage fixed libraries in HAP libs/, because kernel.* and ALLOW_EXTERNAL_NATIVE_CODE permissions do not bypass mandatory codesign validation.",
  "when_to_use": "A self-built native library or executable in app storage fails dlopen ('load library header failed') or execve (EACCES), and adding kernel.* or ALLOW_EXTERNAL_NATIVE_CODE ACL permissions to the profile still leaves loading/execution rejected.",
  "applicability": "OH PC/2in1 and tablet devices enforcing mandatory ELF code-signature verification in musl ldso and execve. Applies across frameworks shipping native addons, plugins or helper executables.",
  "keywords": [
    "codesign",
    "EXEMPT_ANONYMOUS_EXECUTABLE_MEMORY",
    "IGNORE_LIBRARY_VALIDATION",
    "LOAD_INDEPENDENT_LIBRARY",
    "ALLOW_EXTERNAL_NATIVE_CODE",
    "load library header failed",
    "MUSL-LDSO",
    "EACCES",
    "elf sign",
    "dlopen"
  ],
  "related": [
    "native-code-load-location",
    "ohos-exec-helper-permission-section",
    "jit-executable-memory-authorization"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Do not rely on kernel permissions to bypass OH ELF code signing

## When to use

A self-built native library or executable in app storage fails dlopen ('load library header failed') or execve (EACCES), and adding kernel.* or ALLOW_EXTERNAL_NATIVE_CODE ACL permissions to the profile still leaves loading/execution rejected.

## Recommended approach

Sign self-built .so, .node and standalone ELF binaries through the platform signing workflow and stage fixed libraries in HAP libs/, because kernel.* and ALLOW_EXTERNAL_NATIVE_CODE permissions do not bypass mandatory codesign validation.

## Implementation steps

1. Verify whether the failing .so, .node or ELF binary is unsigned or located outside the HAP's signed libs/ directory before modifying ACL permissions.
2. Remove speculative kernel.EXEMPT_ANONYMOUS_EXECUTABLE_MEMORY, kernel.IGNORE_LIBRARY_VALIDATION, kernel.LOAD_INDEPENDENT_LIBRARY and ALLOW_EXTERNAL_NATIVE_CODE declarations if they were only added to load unsigned binaries.
3. Package fixed shared libraries and addons under the HAP module's libs/<abi>/ directory so the build and signing pipeline signs them with the app certificate.
4. For standalone executables or dynamic native artifacts that must be signed outside standard HAP assembly, apply the platform ELF signing tool (and any required .permission section) rather than expecting runtime permissions to waive signature checks.

## Conditions and alternatives

JIT writable-code memory (ALLOW_WRITABLE_CODE_MEMORY) is a separate mechanism for runtime JIT pages and remains required for JIT engines. Codesign policy can vary between debug-mode developer devices and production devices; verify on a non-exempt device configuration.

## Common mistakes

Assuming grantStatus=0 on kernel.* ACL permissions means the loader will accept unsigned libraries. Confusing an unsigned-header failure in MUSL-LDSO with a missing NEEDED dependency or file-mode (chmod +x) error.

## Check it works

Compare an unsigned copy of a minimal .node/.so or ELF against a properly signed copy packaged in HAP libs/ inside the real app process; confirm the signed copy loads while verifying no unused kernel.* ACL permissions remain in module.json5.
