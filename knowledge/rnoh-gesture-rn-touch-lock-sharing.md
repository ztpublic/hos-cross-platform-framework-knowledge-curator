---
{
  "schema_version": 1,
  "id": "rnoh-gesture-rn-touch-lock-sharing",
  "title": "Share RN touches on interruptible RNGH native views and retire on re-attach",
  "topic_key": "input.rnoh-gesture-rn-touch-lock-sharing",
  "area": "input",
  "scope": "framework-specific",
  "frameworks": [
    "react-native"
  ],
  "summary": "Only lock the RNOH gesture root view's RN touch pipeline for handlers that exclusively claim touches, cancel undecided/interruptible handlers when JS blocks native responders, and retire existing handlers on both drop and same-tag re-attach.",
  "when_to_use": "Activating an RNGH native-view or button handler locks out outer React Native touchables/responders, JS responders cannot cancel pending native gestures, or re-attaching a handler under the same tag leaves RN touches permanently locked.",
  "applicability": "RNOH C++ react-native-gesture-handler ports using RNGestureHandlerRootViewComponentInstance. Relevant to nested PC/tablet pointer and touch hierarchies combining RNGH handlers with standard React Native Pressable/Touchable/PanResponder views.",
  "keywords": [
    "RNGestureHandlerRootViewComponentInstance",
    "isHandlingTouches",
    "onNativeResponderBlockChange",
    "cancelsTouchesInView",
    "disallowInterruption",
    "retireHandler",
    "RN touch locked",
    "RNOH"
  ],
  "related": [
    "rnoh-gesture-scroll-frame-hold",
    "rnoh-gesture-scroll-cant-move-takeover"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Share RN touches on interruptible RNGH native views and retire on re-attach

## When to use

Activating an RNGH native-view or button handler locks out outer React Native touchables/responders, JS responders cannot cancel pending native gestures, or re-attaching a handler under the same tag leaves RN touches permanently locked.

## Recommended approach

Only lock the RNOH gesture root view's RN touch pipeline for handlers that exclusively claim touches, cancel undecided/interruptible handlers when JS blocks native responders, and retire existing handlers on both drop and same-tag re-attach.

## Implementation steps

1. Track native component roles on attach (ScrollView, Paragraph/Text, TextInput, RNGestureHandlerButton) so activation knows which native views claim touches exclusively.
2. When activating a handler, call setRootViewHandlingTouches(handler, true) only if cancelsTouchesInView is true and the handler is NOT a touch-sharing Paragraph/Text or an interruptible non-ScrollView, non-TextInput NATIVE_VIEW (where disallowInterruption is false).
3. Override onNativeResponderBlockChange(bool isBlocked) on RNGestureHandlerRootViewComponentInstance: when isBlocked is true and !m_isHandlingTouches, notify the native gesture manager (with rootViewTag) to cancel handlers under that root view that are BEGAN or active interruptible NATIVE_VIEWs (skipping suppressed or held handlers).
4. Factor terminal cleanup (failHandler(handler, cancelled=true), releasing any scroll frame hold, then detaching/disposing the recognizer) into retireHandler() and invoke it both on onDrop and when onAttach replaces an existing handler with the same handlerTag.

## Conditions and alternatives

Handlers that are already ACTIVE (non-interruptible) or waiting on another handler stay active when a JS responder blocks native responders, matching upstream RNGH cancellation semantics.

## Common mistakes

Only detaching the ArkUI recognizer on same-tag re-attach without calling failHandler(), which leaves m_isHandlingTouches stuck true for the rest of the app session. Letting every NATIVE_VIEW handler lock RN touches, which breaks outer RN Touchables wrapping RNGH buttons.

## Check it works

Test an outer RN TouchableOpacity wrapping an RNGH button, a JS PanResponder claiming touch over an undecided RNGH handler, and legacy-API re-attach under the same handlerTag; confirm outer RN touches remain responsive and never lock permanently.
