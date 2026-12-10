---
{
  "schema_version": 1,
  "id": "native-arkui-direct-child-count-not-expand",
  "title": "Count direct ArkUI C-API children with NOT_EXPAND on API 15+",
  "topic_key": "ui.native-arkui-direct-child-count-not-expand",
  "area": "ui",
  "scope": "common",
  "frameworks": [],
  "summary": "When computing a native child insertion index on ArkUI C-API, count direct child slots with weak-linked OH_ArkUI_NodeUtils_GetChildWithExpandMode(..., ARKUI_NOT_EXPAND) on API 15+ instead of getTotalChildCount.",
  "when_to_use": "Inserting a child node at an index derived from ArkUI_NativeNodeAPI_1::getTotalChildCount places the child at the wrong position (for example between or behind internal overlay/selection handle nodes) when Custom, If or ForEach nodes are present.",
  "applicability": "Native C++ ArkUI C-API view containers on OH (phone, tablet, PC/2in1) that mix framework-managed child nodes with declarative ArkTS wrappers or internal overlay/handle nodes across API <15 and API 15+ devices.",
  "keywords": [
    "getTotalChildCount",
    "OH_ArkUI_NodeUtils_GetChildWithExpandMode",
    "ARKUI_NOT_EXPAND",
    "insertChildAt",
    "ArkUI C-API",
    "Custom",
    "ForEach",
    "weak symbol",
    "child index"
  ],
  "related": [
    "native-bridge-weak-optional-runtime-symbol",
    "native-arkui-node-attribute-api-guard"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Count direct ArkUI C-API children with NOT_EXPAND on API 15+

## When to use

Inserting a child node at an index derived from ArkUI_NativeNodeAPI_1::getTotalChildCount places the child at the wrong position (for example between or behind internal overlay/selection handle nodes) when Custom, If or ForEach nodes are present.

## Recommended approach

When computing a native child insertion index on ArkUI C-API, count direct child slots with weak-linked OH_ArkUI_NodeUtils_GetChildWithExpandMode(..., ARKUI_NOT_EXPAND) on API 15+ instead of getTotalChildCount.

## Implementation steps

1. Declare extern "C" int32_t OH_ArkUI_NodeUtils_GetChildWithExpandMode(ArkUI_NodeHandle, int32_t, ArkUI_NodeHandle *, uint32_t) __attribute__((weak)) so binaries stay loadable on OS versions below API 15.
2. When counting direct children of a container node, check OH_ArkUI_NodeUtils_GetChildWithExpandMode != nullptr first.
3. Iterate position = 0, 1, ... calling OH_ArkUI_NodeUtils_GetChildWithExpandMode(node, count, &child, ARKUI_NOT_EXPAND) while it returns 0 and sets a non-null child handle.
4. Fall back to getTotalChildCount(node) when the weak symbol is null (API <15).
5. Subtract any container-owned internal helper nodes (such as touch interrupters or selection handles) from the direct count before computing business-child insertion indices.

## Conditions and alternatives

ARKUI_NOT_EXPAND avoids expanding Custom, If and ForEach wrapper slots, which matches direct native insertion slots on API 15+. On older APIs without the symbol, keep explicit child tracking if Custom/ForEach wrappers can sit alongside managed children.

## Common mistakes

Assuming getTotalChildCount returns only direct native children. Hard-linking OH_ArkUI_NodeUtils_GetChildWithExpandMode without __attribute__((weak)), which breaks loading on pre-API 15 systems. Forgetting to reset child = nullptr between loop iterations.

## Check it works

Insert and reorder children in a container holding both Custom/ForEach nodes and internal overlay/handle nodes on API 15+ and pre-API 15 targets; confirm business children land at the exact expected visual and hit-test index.
