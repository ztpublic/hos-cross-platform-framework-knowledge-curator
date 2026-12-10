---
{
  "schema_version": 1,
  "id": "native-arkui-dialog-keyboard-avoid-bounds",
  "title": "Keep ArkUI native dialog content aligned when the keyboard opens",
  "topic_key": "layout.native-arkui-dialog-keyboard-avoid-bounds",
  "area": "layout",
  "scope": "common",
  "frameworks": [],
  "summary": "Position native dialog content with explicit size plus NODE_OFFSET inside its wrapper Column, and disable default dialog keyboard avoidance on API 19+ (or clear the 16 vp distance on API 15-18) when the framework manages full-window modal layout itself.",
  "when_to_use": "Content inside an ArkUI_NativeDialogHandle shifts unexpectedly or its wrapper Column shrinks below the full-window Dialog bounds whenever the soft keyboard opens.",
  "applicability": "Native C++ ArkUI custom modal/dialog hosts (ArkUI_NativeDialogAPI_1/2/3) on OH devices including 2in1/tablet with on-screen or virtual keyboards. Check OH_GetSdkApiVersion() before querying Dialog API v2/v3 interfaces.",
  "keywords": [
    "ArkUI_NativeDialogHandle",
    "ArkUI_NativeDialogAPI_3",
    "setKeyboardAvoidMode",
    "ARKUI_KEYBOARD_AVOID_MODE_NONE",
    "ArkUI_NativeDialogAPI_2",
    "setKeyboardAvoidDistance",
    "NODE_OFFSET",
    "dialog layout",
    "keyboard avoidance"
  ],
  "related": [
    "native-arkui-node-attribute-api-guard",
    "native-subwindow-async-transaction",
    "rnoh-keyboard-avoidance-animated-insets"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Keep ArkUI native dialog content aligned when the keyboard opens

## When to use

Content inside an ArkUI_NativeDialogHandle shifts unexpectedly or its wrapper Column shrinks below the full-window Dialog bounds whenever the soft keyboard opens.

## Recommended approach

Position native dialog content with explicit size plus NODE_OFFSET inside its wrapper Column, and disable default dialog keyboard avoidance on API 19+ (or clear the 16 vp distance on API 15-18) when the framework manages full-window modal layout itself.

## Implementation steps

1. When setting the frame of a modal root hosted in ArkUI_NativeDialogHandle, apply width/height via NODE_WIDTH/NODE_HEIGHT and apply x/y via NODE_OFFSET rather than removing it from the dialog wrapper Column's normal layout.
2. Query OH_GetSdkApiVersion() after attaching the content node with setContent(dialogNode, contentNode).
3. On API 19+, obtain ArkUI_NativeDialogAPI_3 via OH_ArkUI_GetModuleInterface(ARKUI_NATIVE_DIALOG, ...) and call setKeyboardAvoidMode(dialogNode, ARKUI_KEYBOARD_AVOID_MODE_NONE) when non-null.
4. On API 15-18 (or when the v3 interface is absent), obtain ArkUI_NativeDialogAPI_2 and call setKeyboardAvoidDistance(dialogNode, 0, ARKUI_LENGTH_METRIC_UNIT_VP) to clear the default 16 vp keyboard avoidance gap.
5. Handle keyboard inset avoidance in the framework's own modal layout layer so dialog bounds and hit-test geometry stay consistent.

## Conditions and alternatives

Only disable system dialog keyboard avoidance when your application or UI framework already adjusts modal content for the keyboard. On API <15, neither v2 nor v3 dialog avoidance interfaces are available, so test keyboard behavior separately.

## Common mistakes

Calling ArkUI_NativeDialogAPI_3 unconditionally without checking OH_GetSdkApiVersion() and null function pointers. Leaving the default keyboard avoidance active while also applying framework keyboard insets (double-shifting or shrinking origBounds).

## Check it works

Open a full-window native dialog containing a focused text field, show and hide the soft keyboard, and verify the wrapper Column bounds match the Dialog window bounds and controls remain clickable at their painted coordinates.
