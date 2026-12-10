/*
 * Copyright (c) 2026 Huawei Device Co., Ltd. All rights reserved
 * Use of this source code is governed by a MIT license that can be
 * found in the LICENSE file.
 */
#pragma once
/** The state the manager keeps: a record per handler, a context per node, and
 * the two structs the scroll judge works with. Plain data. */
#include "RNOH/ArkTSMessageHandler.h"
#include "native/PointerVelocityTracker.h"
#include <arkui/native_gesture.h>
#include <arkui/native_node.h>
#include <chrono>
#include <folly/dynamic.h>
#include <memory>
#include <vector>

namespace rnoh {

class ComponentInstance;
class NativeGestureManager;
class RecognizerSpec;

enum class GestureType {
  TAP,
  LONG_PRESS,
  PAN,
  PINCH,
  ROTATION,
  FLING,
  NATIVE_VIEW,
  MANUAL,
  FORCE_TOUCH,
};

/** One finger, as last seen in the raw stream. Touches-up and -cancelled are
 * served from here, not from their raw event: a gesture END carries the list
 * frozen at the press, or no pointer at all. */
struct TrackedTouch {
  int rawId = -1; // ArkUI contact id, counts from 10000, means nothing to JS
  int id = 0;     // RNGH pointer id: lowest free id at landing
  double x = 0, y = 0, absX = 0, absY = 0;
};

struct NativeGestureHandler {
  int handlerTag = 0;
  uint64_t attachSeq = 0; // ATTACH arrival order; a node's handlers keep it
  int viewTag = 0;
  int actionType = 0;
  GestureType type = GestureType::TAP;
  const RecognizerSpec *spec = nullptr;
  folly::dynamic config = folly::dynamic::object();
  std::weak_ptr<RNInstance> instance;
  NativeGestureManager *manager = nullptr;

  // Relations (RNGH handler tags), enforced at EMISSION level: ArkUI's judge
  // has no "hold" verdict, so only what JS observes can be gated. The
  // registry is manager-global, so relations work across subtrees.
  std::vector<int> waitFor;
  std::vector<int> simultaneousWith;
  std::vector<int> blocks;

  // --- native pieces ---
  ArkUI_GestureRecognizer *recognizer = nullptr;
  ArkUI_NodeHandle node = nullptr;
  double scale = 1;
  int attachRetries = 0;
  double width = 0; // vp
  double height = 0;
  bool isScrollContainer = false; // activates on scroll start, not touch down
  /** Upstream TextViewHook: RN's Pressability owns the press, so this stays
   * BEGAN until the lift and never locks RN's touches. */
  bool isTextView = false;
  /** Upstream EditTextHook: takes the touch from RN once it activates. */
  bool isTextInput = false;
  /** An RNGH button (RawButton and everything built on it), whose `exclusive`
   * prop decides whether another finger may press a second one. */
  bool isButton = false;
  /** Lifted while a waitFor hold delayed the activation, so the release
   * activates AND ends — no later lift will. */
  bool liftedWhileHeld = false;
  std::vector<ArkUI_NodeHandle> guardedScrollNodes;
#if RNGH_USE_COMMON_INTERFACE_FROM_RNSVG
  /** Non-zero for a react-native-svg shape: the <Svg> whose node and frame the
   * handler borrows. Such a handler opens a session only on a geometry hit. */
  int svgRootTag = 0;
  bool svgMissed = false;
#endif

  // --- orchestrator state (reset per touch session) ---
  int state = 0; // RNGH State (UNDETERMINED)
  bool inSession = false;
  bool suppressed = false; // terminal this session; drop recognizer events
  bool recognizerAccepted = false;
  bool held = false;             // accepted but waiting for waitFor targets
  bool streamingUpdates = false; // continuous gesture emitting updates
  // Adoption (cross-tree overlap): the session was opened by GEOMETRY, not
  // by this node's sentinels — an overlapped sibling related to a handler
  // that DID get the touch is fed that node's stream instead.
  bool adopted = false;
  ArkUI_NodeHandle adoptFeedNode = nullptr;
  double absOriginX = 0, absOriginY = 0; // captured at adoption, vp
  /** RN's own touch pipeline is locked while this handler is active. */
  bool lockedRootTouches = false;
  int lockedRootViewTag = -1; // which root holds that lock (-1 unlocked)
  int failurePollsLeft = 0;

  // --- touch tracking (vp) ---
  int pointerCount = 0;
  /** The most fingers down this press: a lift with too few fails at once
   * instead of waiting out the failure poll. */
  int maxPointersSeen = 0;
  double downX = 0, downY = 0;
  double lastX = 0, lastY = 0, lastAbsX = 0, lastAbsY = 0;
  std::vector<TrackedTouch> trackedTouches; // touch-down order; empty between sessions
  /** Travelled before activation: upstream restarts the translation at the
   * activation point, so a gated pan never reports its gate as translation. */
  double panOriginX = 0, panOriginY = 0;
  /** Pan's own anchor and tracker, apart from lastX/downX because upstream
   * runs three pointer conventions at once — see panTrackWindowPoint. */
  double panDownX = 0, panDownY = 0;
  double panTrackX = 0, panTrackY = 0;
  /** The translation as of the sample before the last, for the judge: window
   * space like the translation itself, so a scaled or rotated view does not
   * shrink the distance the judge sees the way a local delta would. */
  double panTranslationBeforeX = 0, panTranslationBeforeY = 0;
  /** Its own, because pointerCount is consumed by the touch transitions. */
  int panPointerCount = 0;
  std::chrono::steady_clock::time_point downTime{};
  /** Its node session is already closed when a waiter asks in the same touch. */
  std::chrono::steady_clock::time_point endedAt{};
  int pointerType = 0;                    // RNGH PointerType (TOUCH=0, STYLUS=1, MOUSE=2)
  PointerVelocityTracker velocityTracker; // window vp, so velocity follows the finger through transforms
  double velocityX = 0, velocityY = 0;    // vp/s, for the payloads and the minVelocity* gates
  int tapCount = 0;
  int pressGeneration = 0; // invalidates any pending timer of the previous press

  // --- per-kind extras ---
  std::chrono::steady_clock::time_point pressStart{};
  /** Last pressure inside the [minForce, maxForce] window (ForceTouch). */
  double lastForce = 0;
  bool flingFired = false;
  std::chrono::steady_clock::time_point flingDeadline{};
  double lastValue = 0; // pinch scale / rotation angle (radians)
  int64_t lastValueTimeNs = 0;
  double lastVelocity = 0;
};

/** An adopted handler's local space goes through the window origin. */
[[nodiscard]] inline TrackedTouch actingPointer(const NativeGestureHandler &handler, const TrackedTouch &point) {
  TrackedTouch sample = point;
  if (handler.adopted) {
    sample.x = point.absX - handler.absOriginX;
    sample.y = point.absY - handler.absOriginY;
  }
  return sample;
}

[[nodiscard]] inline double panTranslationX(const NativeGestureHandler &h) {
  return h.panTrackX - h.panDownX - h.panOriginX;
}
[[nodiscard]] inline double panTranslationY(const NativeGestureHandler &h) {
  return h.panTrackY - h.panDownY - h.panOriginY;
}

/** Fed from both touch streams, so every payload and gate reads one velocity;
 * the pan's tracked point, so it follows the finger the translation does. */
inline void trackVelocity(NativeGestureHandler &h, int64_t timeNs) {
  h.velocityTracker.add(h.panTrackX, h.panTrackY, timeNs);
  h.velocityTracker.velocity(h.velocityX, h.velocityY);
}

/** One PARALLEL group per node, sentinels first. */
struct NodeContext {
  NativeGestureManager *manager = nullptr;
  ArkUI_NodeHandle node = nullptr;
  int viewTag = 0;
  /** Owner at creation: ArkUI reuses freed node handles (discardStaleNodeContext). */
  std::weak_ptr<ComponentInstance> component;
  ArkUI_GestureRecognizer *group = nullptr;
  ArkUI_GestureRecognizer *sentinelPress = nullptr;
  ArkUI_GestureRecognizer *sentinelPan = nullptr;
  std::vector<NativeGestureHandler *> handlers;
  bool touchActive = false;
  bool touchEventRegistered = false; // else the pan sentinel feeds the tracker
  /** Kept from before the session opens: the first downs precede the press
   * sentinel's accept, whose raw event places only the acting finger, so the
   * session lands these when it opens. */
  std::vector<TrackedTouch> platformFingers;
  /** Fingers that lifted before any session opened; replayed once one does. */
  std::vector<TrackedTouch> liftedBeforeSession;
  /** The press sentinel ended with fingers still down. */
  bool closeOnLastPlatformUp = false;
  /** Opened by openButtonSessionFromNodeTouch: a late sentinel accept must
   * not take it for a stale session. */
  bool sessionFromNodeTouch = false;
  bool responseRegionExpanded = false;
};

/** A native scroll node guarded by the interrupter (judge). */
struct ScrollGuard {
  int refCount = 0;
  /** Lets the judge read the scroll's extent. A reused node handle can
   * point here at a different ScrollView, so check its node before use. */
  std::weak_ptr<ComponentInstance> scrollView;
};

/** What a scroll's built-in pan asks the judge with. */
struct ScrollAsk {
  ArkUI_GestureDirectionMask mask = 0;
  double offsetXpx = 0, offsetYpx = 0;
  bool hasOffsets = false;
  double windowXpx = 0, windowYpx = 0;
  bool hasWindowPoint = false;
  /** The scroll's gesture event, to open a NativeView session the sentinels missed. */
  ArkUI_GestureEvent *event = nullptr;
};

} // namespace rnoh
