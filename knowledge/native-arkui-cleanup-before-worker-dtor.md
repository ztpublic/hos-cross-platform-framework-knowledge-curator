---
{
  "schema_version": 1,
  "id": "native-arkui-cleanup-before-worker-dtor",
  "title": "Tear down ArkUI gestures and handles in main-thread OnDestroy",
  "topic_key": "lifecycle.native-arkui-cleanup-before-worker-dtor",
  "area": "lifecycle",
  "scope": "common",
  "frameworks": [],
  "summary": "Detach ArkUI gesture recognizers, scroll observers and auxiliary handle nodes inside the main-thread OnDestroy hook instead of waiting for ~View(), because the last shared_ptr reference can drop on a background timer or worker thread.",
  "when_to_use": "The application aborts on a worker/timer thread (such as uv_run/TimerCloseCb) inside a C++ view destructor when tearing down ArkUI gestures or helper nodes triggers a main-thread assertion.",
  "applicability": "Native C++ ArkUI C-API wrappers shared across UI and worker/timer threads via std::shared_ptr (applicable across OH PC, tablet and phone apps).",
  "keywords": [
    "OnDestroy",
    "main thread",
    "removeGestureFromNode",
    "shared_ptr destructor",
    "uv_run",
    "worker thread crash",
    "ArkUI gesture cleanup",
    "CleanupHandleNodes"
  ],
  "related": [
    "kmp-kuikly-ohos-sync-gesture-context-scheduling",
    "native-event-loop-handle-teardown"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Tear down ArkUI gestures and handles in main-thread OnDestroy

## When to use

The application aborts on a worker/timer thread (such as uv_run/TimerCloseCb) inside a C++ view destructor when tearing down ArkUI gestures or helper nodes triggers a main-thread assertion.

## Recommended approach

Detach ArkUI gesture recognizers, scroll observers and auxiliary handle nodes inside the main-thread OnDestroy hook instead of waiting for ~View(), because the last shared_ptr reference can drop on a background timer or worker thread.

## Implementation steps

1. Audit every C++ view destructor (~View) for calls into ArkUI node/gesture APIs (removeGestureFromNode, disposeNode, unregisterNodeEvent) or main-thread-checked helpers.
2. Move idempotent UI teardown (releasing input sessions, stopping scroll-view observers, detaching/disposing selection handle or overlay nodes) into the explicit main-thread OnDestroy() lifecycle method.
3. Ensure OnDestroy() clears pointers and sets flags so running the same cleanup again in ~View() is a no-op if OnDestroy() already ran on the UI thread.
4. Avoid capturing strong std::shared_ptr<View> inside long-lived background timer lambdas when std::weak_ptr suffices, so destruction does not race with page teardown.

## Conditions and alternatives

If a code path can destroy a view wrapper without calling OnDestroy(), dispatch any remaining ArkUI node/gesture disposal back to the UI thread rather than invoking ArkUI APIs from a worker destructor.

## Common mistakes

Assuming std::shared_ptr<View> always drops its last reference on the UI thread when removal lambdas or timers also hold references. Cleaning up only input sessions in OnDestroy while leaving gesture-attached handle nodes to ~View().

## Check it works

Rapidly mount and unmount pages with active text selection handles and delayed timers/callbacks; confirm OnDestroy runs on the UI thread, no ArkUI call executes from worker threads, and no handle nodes leak.
