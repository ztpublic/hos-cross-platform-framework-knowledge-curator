---
{
  "schema_version": 1,
  "id": "rnoh-gesture-scroll-cant-move-takeover",
  "title": "Reject non-scrollable ArkUI ScrollView pan takeover over RNGH handlers",
  "topic_key": "input.rnoh-gesture-scroll-cant-move-takeover",
  "area": "input",
  "scope": "framework-specific",
  "frameworks": [
    "react-native"
  ],
  "summary": "Track a weak pointer to each guarded ScrollView and reject ArkUI's built-in scroll pan in the gesture interrupter when the scroll cannot move on its axis and taking over would cancel a competing handler or pressed button.",
  "when_to_use": "A PanGestureHandler (for example activeOffsetY ±10) or pressed button inside a React Native ScrollView whose content fits within the viewport rarely activates on OHOS, because ArkUI's bounce-enabled scroll pan wins at ~5 vp and cancels the handler.",
  "applicability": "RNOH C++ react-native-gesture-handler ports using ArkUI gesture interrupters on ScrollViewComponentInstance. Relevant to PC/tablet touch and trackpad drags inside short scrollable containers.",
  "keywords": [
    "ScrollView",
    "PanGestureHandler",
    "activeOffsetY",
    "alwaysBounceVertical",
    "GESTURE_INTERRUPT_RESULT_REJECT",
    "judgeNativeScroll",
    "PullToRefreshView",
    "RNOH",
    "ArkUI scroll pan"
  ],
  "related": [
    "rnoh-gesture-scroll-frame-hold",
    "rnoh-gesture-rn-touch-lock-sharing"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Reject non-scrollable ArkUI ScrollView pan takeover over RNGH handlers

## When to use

A PanGestureHandler (for example activeOffsetY ±10) or pressed button inside a React Native ScrollView whose content fits within the viewport rarely activates on OHOS, because ArkUI's bounce-enabled scroll pan wins at ~5 vp and cancels the handler.

## Recommended approach

Track a weak pointer to each guarded ScrollView and reject ArkUI's built-in scroll pan in the gesture interrupter when the scroll cannot move on its axis and taking over would cancel a competing handler or pressed button.

## Implementation steps

1. Store a std::weak_ptr<ComponentInstance> to the guarded ScrollView inside the scroll-guard record keyed by ArkUI_NodeHandle, updating it if an ArkUI node handle is reused by a newer ScrollView.
2. Before reading scroll extent in the gesture interrupter, lock the weak_ptr, verify dynamic_pointer_cast<ScrollViewComponentInstance> succeeds, and confirm scrollView->getLocalRootArkUINode().getArkUINodeHandle() still matches the callback's node handle.
3. Exempt ScrollViews whose parent component is PullToRefreshView (whose built-in pan drives pull-to-refresh even when content fits) and treat missing state as movable.
4. Check whether the scroll cannot move on the requested axis (content size <= viewport size + tolerance and |offset| <= tolerance for the ask's horizontal/vertical direction mask).
5. Return GESTURE_INTERRUPT_RESULT_REJECT only when the scroll cannot move AND taking over would actually cancel a competing gesture handler or an interruptible pressed button; when nobody would be cancelled, let the scroll keep the touch and bounce.

## Conditions and alternatives

Depends on RNOH ScrollViewComponentInstance state and layout metrics APIs. Keep a small vp tolerance for floating-point layout comparison so sub-pixel rounding does not falsely classify a fitting container as scrollable.

## Common mistakes

Rejecting the scroll pan unconditionally when content fits (which breaks standalone overscroll bounce and PullToRefreshView). Caching a raw ScrollView pointer or skipping handle-identity verification after ArkUI node reuse.

## Check it works

Place a PanGestureHandler (activeOffsetY ±10) and an RNGH button inside both a short (non-scrollable) and long (scrollable) ScrollView with alwaysBounceVertical enabled, plus inside a PullToRefreshView; confirm pan activates in the short ScrollView, pull-to-refresh still works, and empty-space bounce still works.
