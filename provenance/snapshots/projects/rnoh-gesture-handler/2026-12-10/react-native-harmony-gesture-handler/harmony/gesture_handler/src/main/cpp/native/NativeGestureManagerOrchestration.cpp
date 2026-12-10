/*
 * Copyright (c) 2026 Huawei Device Co., Ltd. All rights reserved
 * Use of this source code is governed by a MIT license that can be
 * found in the LICENSE file.
 */
/** The RNGH state machine: begin/activate/end/fail, the relations, the timers,
 * the activation gates, and the recognizer callbacks. */
#include "NativeGestureManager.h"
#include "RNOH/RNInstanceCAPI.h"
#include "componentInstances/RNGestureHandlerButtonComponentInstance.h"
#include "componentInstances/RNGestureHandlerRootViewComponentInstance.h"
#include "native/GestureConfig.h"
#include "native/PointerSampling.h"
#include "native/RecognizerSpec.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <glog/logging.h>
#include <utility>

namespace rnoh {

[[nodiscard]] static double pinchOrRotationValue(const NativeGestureHandler &handler, ArkUI_GestureEvent *event) {
  return handler.type == GestureType::PINCH ? OH_ArkUI_PinchGesture_GetScale(event)
                                            : degreesToRadians(OH_ArkUI_RotationGesture_GetAngle(event));
}

// --- Orchestration core ---

void NativeGestureManager::beginHandler(NativeGestureHandler &handler) {
  handler.inSession = true;
  handler.state = BEGAN;
  this->emitStateChange(handler, BEGAN, UNDETERMINED);
}

bool NativeGestureManager::areSimultaneous(const NativeGestureHandler &a, const NativeGestureHandler &b) const {
  return containsTag(a.simultaneousWith, b.handlerTag) || containsTag(b.simultaneousWith, a.handlerTag);
}

void NativeGestureManager::requestActivation(NativeGestureHandler &handler, bool fromStateManager) {
  if (!handler.inSession || handler.suppressed || handler.state == ACTIVE) {
    return;
  }
  // manualActivation leaves activation to the StateManager
  if (!fromStateManager && cfgBool(handler.config, "manualActivation", false)) {
    return;
  }
  if (this->hasSucceededWaitTarget(handler)) {
    // notifyWaitersAbout only reaches waiters that were already holding,
    // and this one asked after the target had already succeeded
    this->failHandler(handler, /* cancelled */ true);
    return;
  }
  // upstream tryActivate: shouldBeCancelledByActiveHandler is asked BEFORE
  // the wait, and a parked ancestor counts as active there
  if (this->isCancelledByActiveHandler(handler)) {
    this->failHandler(handler, /* cancelled */ true);
    return;
  }
  if (this->isWaitingOnUndecidedTargets(handler)) {
    handler.held = true;
    return;
  }
  this->activateHandler(handler);
}

bool NativeGestureManager::anyWaitTarget(const NativeGestureHandler &handler,
                                         const std::function<bool(const NativeGestureHandler &)> &predicate) const {
  for (const int tag : handler.waitFor) {
    auto it = m_handlersByTag.find(tag);
    if (it != m_handlersByTag.end() && it->second.get() != &handler && predicate(*it->second)) {
      return true;
    }
  }
  for (const auto &[tag, other] : m_handlersByTag) {
    if (other.get() != &handler && containsTag(other->blocks, handler.handlerTag) && predicate(*other)) {
      return true;
    }
  }
  return false;
}

/** END means the target SUCCEEDED, so its waiter must be cancelled. */
bool NativeGestureManager::hasSucceededWaitTarget(const NativeGestureHandler &handler) const {
  // only THIS touch: nothing resets inSession/state off the target's own node
  return this->anyWaitTarget(handler, [&](const NativeGestureHandler &target) {
    if (!target.inSession || target.state != END) {
      return false;
    }
    // ended at this lift: its session is already closed, so the END time decides
    if (target.endedAt >= handler.downTime) {
      return true;
    }
    const auto *nodeCtx = this->sessionNodeOf(target);
    return nodeCtx != nullptr && nodeCtx->touchActive;
  });
}

bool NativeGestureManager::isWaitingOnUndecidedTargets(const NativeGestureHandler &handler) const {
  // Sessions open node by node down the hit chain, so a target above us may
  // not be in session yet. Upstream records every handler first, so such a
  // target counts as undecided.
  const auto *askerNode = this->sessionNodeOf(handler);
  const bool touchDown = askerNode != nullptr && askerNode->touchActive;
  return this->anyWaitTarget(handler, [&](const NativeGestureHandler &target) {
    if (target.inSession && !target.suppressed) {
      return target.state != END; // a live session: undecided unless it succeeded
    }
    // a terminal state counts only if it settled in this touch; otherwise
    // it is left over from an earlier one
    const auto *targetNode = this->sessionNodeOf(target);
    if (target.inSession && targetNode != nullptr && targetNode->touchActive) {
      return false;
    }
    return touchDown && target.node != nullptr && cfgBool(target.config, "enabled", true) &&
           this->isDescendantView(handler, target.viewTag);
  });
}

bool NativeGestureManager::waitsOnTag(const NativeGestureHandler &handler, int tag) const {
  if (containsTag(handler.waitFor, tag)) {
    return true;
  }
  const auto it = m_handlersByTag.find(tag);
  return it != m_handlersByTag.end() && containsTag(it->second->blocks, handler.handlerTag);
}

/** Exclusivity normally cancels the losing waiters at activation; this also
 * covers waiters that are simultaneous with the target. */
void NativeGestureManager::notifyWaitersAbout(NativeGestureHandler &settled) {
  const bool succeeded = settled.state == END;
  for (auto &[tag, other] : m_handlersByTag) {
    auto &g = *other;
    if (&g == &settled || !g.held || !g.inSession || g.suppressed) {
      continue;
    }
    if (!this->waitsOnTag(g, settled.handlerTag)) {
      continue;
    }
    if (succeeded) {
      this->failHandler(g, /* cancelled */ true);
    } else if (!this->isWaitingOnUndecidedTargets(g)) {
      // upstream tryActivate: a released waiter whose touch someone
      // else now owns is cancelled, not activated
      if (this->isCancelledByActiveHandler(g)) {
        this->failHandler(g, /* cancelled */ true);
      } else {
        this->activateHandler(g);
      }
    }
  }
}

/** Something waits on it: a scroll held for it needs this node's gates alive. */
bool NativeGestureManager::isWaitTarget(const NativeGestureHandler &handler) const {
  return std::any_of(m_handlersByTag.begin(), m_handlersByTag.end(), [&](const auto &entry) {
    return entry.second.get() != &handler && this->waitsOnTag(*entry.second, handler.handlerTag);
  });
}

/** Gated by a GESTURE. Waiting on another NativeView is the platform's own
 * hierarchy deciding, and stays on the optimistic path. */
bool NativeGestureManager::hasWaitRelations(const NativeGestureHandler &handler) const {
  for (int tag : handler.waitFor) {
    auto it = m_handlersByTag.find(tag);
    if (it != m_handlersByTag.end() && it->second->type != GestureType::NATIVE_VIEW) {
      return true;
    }
  }
  for (const auto &[tag, other] : m_handlersByTag) {
    if (other->type != GestureType::NATIVE_VIEW && containsTag(other->blocks, handler.handlerTag)) {
      return true;
    }
  }
  return false;
}

bool NativeGestureManager::isDescendantView(const NativeGestureHandler &handler, int ancestorViewTag) const {
  auto instanceCAPI = instanceCapiOf(handler);
  return instanceCAPI != nullptr && isUnderView(*instanceCAPI, handler.viewTag, ancestorViewTag);
}

bool NativeGestureManager::isCancelledByActiveHandler(const NativeGestureHandler &handler) const {
  for (const auto &[tag, other] : m_handlersByTag) {
    const auto &h = *other;
    if (&h == &handler || !h.inSession || h.suppressed) {
      continue;
    }
    // upstream parks a waiter already ACTIVE, so a parked continuous
    // handler still under the finger vetoes like an active one
    const bool activeLike = h.state == ACTIVE || (h.held && h.spec->isContinuous() && !h.liftedWhileHeld);
    if (!activeLike) {
      continue;
    }
    if (this->areSimultaneous(h, handler)) {
      continue;
    }
    // an interruptible native view recognizes alongside undecided
    // handlers, so it never vetoes
    if (h.type == GestureType::NATIVE_VIEW && !cfgBool(h.config, "disallowInterruption", false)) {
      continue;
    }
    // upstream shouldBeCancelledByActiveHandler: cancels what is UNDER it
    if (this->isDescendantView(handler, h.viewTag)) {
      return true;
    }
  }
  return false;
}

void NativeGestureManager::activateHandler(NativeGestureHandler &handler) {
  if (!handler.inSession || handler.suppressed || handler.state == ACTIVE) {
    return;
  }
  handler.held = false;
  const int oldState = handler.state;
  handler.state = ACTIVE;
  if (handler.type == GestureType::PAN) {
    // upstream PanGestureHandler.activate() -> resetProgress()
    handler.panOriginX = handler.panTrackX - handler.panDownX;
    handler.panOriginY = handler.panTrackY - handler.panDownY;
  }
  if (handler.isScrollContainer) {
    this->setScrollFramesHeld(handler, false);
  }
  // a Text never takes the touch from RN at all (see isTextView), and neither
  // does an interruptible native view: upstream it recognizes alongside the
  // root view handler, which only a scroll or a text input cancels
  const bool sharesTouchWithRN =
    handler.isTextView || (handler.type == GestureType::NATIVE_VIEW && !handler.isScrollContainer &&
                           !handler.isTextInput && !cfgBool(handler.config, "disallowInterruption", false));
  if (cfgBool(handler.config, "cancelsTouchesInView", true) && !sharesTouchWithRN) {
    this->setRootViewHandlingTouches(handler, true);
  }
  this->emitStateChange(handler, ACTIVE, oldState);
  this->emitUpdate(handler);
  this->cancelCompetitorsOf(handler);
  if (handler.spec->isContinuous() && !handler.liftedWhileHeld) {
    handler.streamingUpdates = true;
  } else if (handler.type == GestureType::TAP || handler.type == GestureType::FLING || handler.liftedWhileHeld) {
    // a waiter released after the finger lifted: upstream makeActive sends
    // the synthetic ACTIVE -> END right away
    this->endHandler(handler);
  }
}

void NativeGestureManager::endHandler(NativeGestureHandler &handler) {
  if (handler.state != ACTIVE && handler.state != BEGAN) {
    return;
  }
  // a BEGAN -> END finalizes successfully, without an onEnd
  const int oldState = handler.state;
  this->cancelTrackedTouches(handler);
  handler.state = END;
  handler.endedAt = std::chrono::steady_clock::now();
  handler.streamingUpdates = false;
  handler.suppressed = true;
  handler.held = false;
  this->setRootViewHandlingTouches(handler, false);
  this->emitStateChange(handler, END, oldState);
  this->notifyWaitersAbout(handler);
}

void NativeGestureManager::failHandler(NativeGestureHandler &handler, bool cancelled) {
  if (!handler.inSession || handler.suppressed) {
    return;
  }
  this->cancelTrackedTouches(handler);
  const int oldState = handler.state;
  // A gated ScrollView cancelled mid-touch must stay still for the rest of
  // it, and the handoff from an inner list hitting its edge would move it
  // without ever asking the judge. Ungated ones keep RNOH's own handoff.
  if (cancelled && handler.isScrollContainer && (oldState == BEGAN || oldState == ACTIVE) &&
      this->hasWaitRelations(handler)) {
    auto nodeIt = m_nodes.find(handler.node);
    if (nodeIt != m_nodes.end() && nodeIt->second->touchActive) {
      this->setScrollFramesHeld(handler, true);
    }
  }
  handler.suppressed = true;
  handler.held = false;
  handler.streamingUpdates = false;
  this->setRootViewHandlingTouches(handler, false);
  if (oldState == ACTIVE) {
    handler.state = CANCELLED;
    this->emitStateChange(handler, CANCELLED, ACTIVE);
  } else if (oldState == BEGAN) {
    handler.state = cancelled ? CANCELLED : FAILED;
    this->emitStateChange(handler, handler.state, BEGAN);
  } else {
    handler.state = cancelled ? CANCELLED : FAILED;
  }
  this->notifyWaitersAbout(handler);
}

static std::shared_ptr<RNGestureHandlerRootViewComponentInstance> rootViewAround(RNInstanceCAPI &instanceCAPI,
                                                                                 int viewTag) {
  auto componentInstance = instanceCAPI.findComponentInstanceByTag(viewTag);
  auto ancestor = componentInstance != nullptr ? componentInstance->getParent().lock() : nullptr;
  for (; ancestor != nullptr; ancestor = ancestor->getParent().lock()) {
    if (auto rootView = std::dynamic_pointer_cast<RNGestureHandlerRootViewComponentInstance>(ancestor)) {
      return rootView;
    }
  }
  return nullptr;
}

/** Upstream a JS responder blocking the native one activates the root handler,
 * which cancels what is undecided and any interruptible native view. An active
 * handler stays, and so does one waiting on another: shouldBeCancelledBy
 * decides for those, and it defaults to no. */
void NativeGestureManager::onNativeResponderBlocked(const Context &ctx) {
  const int rootViewTag = asInt(ctx.messagePayload["rootViewTag"], 0);
  std::vector<int> tagsToCancel;
  for (const auto &[tag, handlerPtr] : m_handlersByTag) {
    const auto &h = *handlerPtr;
    if (!h.inSession || h.suppressed || h.held) {
      continue;
    }
    const bool interruptibleNativeView =
      h.type == GestureType::NATIVE_VIEW && !cfgBool(h.config, "disallowInterruption", false);
    if (h.state != BEGAN && !(h.state == ACTIVE && interruptibleNativeView)) {
      continue;
    }
    auto instanceCAPI = instanceCapiOf(h);
    auto rootView = instanceCAPI != nullptr ? rootViewAround(*instanceCAPI, h.viewTag) : nullptr;
    if (rootView != nullptr && rootView->getTag() == rootViewTag) {
      tagsToCancel.push_back(tag);
    }
  }
  for (int tag : tagsToCancel) {
    auto *h = this->findHandler(tag);
    if (h != nullptr && h->inSession && !h->suppressed) {
      this->failHandler(*h, /* cancelled */ true);
    }
  }
}

/** While a handler is ACTIVE the ancestor root view reports isHandlingTouches
 * and RN's own touch pipeline backs off. */
void NativeGestureManager::setRootViewHandlingTouches(NativeGestureHandler &handler, bool handling) {
  if (handling == handler.lockedRootTouches) {
    return;
  }
  auto instanceCAPI = instanceCapiOf(handler);
  if (instanceCAPI == nullptr) {
    return;
  }
  std::shared_ptr<RNGestureHandlerRootViewComponentInstance> rootView;
  if (handling) {
    rootView = rootViewAround(*instanceCAPI, handler.viewTag);
  } else {
    // by tag: the handler's own view may already be gone
    rootView = std::dynamic_pointer_cast<RNGestureHandlerRootViewComponentInstance>(
      instanceCAPI->findComponentInstanceByTag(handler.lockedRootViewTag));
  }
  handler.lockedRootTouches = handling && rootView != nullptr;
  handler.lockedRootViewTag = handler.lockedRootTouches ? rootView->getTag() : -1;
  if (rootView == nullptr) {
    return;
  }
  if (!handling) {
    // every ACTIVE handler under this root holds the lock, not just the
    // last one to touch it
    for (const auto &[tag, other] : m_handlersByTag) {
      if (other.get() != &handler && other->lockedRootTouches && other->lockedRootViewTag == rootView->getTag() &&
          other->inSession && !other->suppressed && other->state == ACTIVE) {
        return;
      }
    }
  }
  rootView->setIsHandlingTouches(handling);
}

/** One winner cancels the session — except an interruptible native view, which
 * recognizes alongside anything not yet active and is cancelled by whichever of
 * those activates later. disallowInterruption flips both halves. */
void NativeGestureManager::cancelCompetitorsOf(NativeGestureHandler &winner) {
  const bool interruptibleNativeViewWon = winner.type == GestureType::NATIVE_VIEW && !winner.isTextView &&
                                          !cfgBool(winner.config, "disallowInterruption", false);
  for (auto &[tag, other] : m_handlersByTag) {
    auto &g = *other;
    if (&g == &winner || !g.inSession || g.suppressed) {
      continue;
    }
    if (this->areSimultaneous(g, winner)) {
      continue;
    }
    if (g.type == GestureType::NATIVE_VIEW && winner.type == GestureType::NATIVE_VIEW && g.viewTag == winner.viewTag) {
      // ScrollView wrapper + Gesture.Native on one view: one scroll, not competitors
      continue;
    }
    if (this->isButtonOnOtherFinger(g, winner)) {
      // upstream never cancels across handlers sharing no pointer: two
      // non-exclusive buttons stay pressed side by side, and a button under
      // a second finger leaves the first finger's drag alone
      continue;
    }
    if (g.type == GestureType::NATIVE_VIEW && g.state == ACTIVE && cfgBool(g.config, "disallowInterruption", false)) {
      continue;
    }
    if (interruptibleNativeViewWon && g.state != ACTIVE && !g.held &&
        (!winner.isScrollContainer || g.spec->survivesScrollTakeover(g.config))) {
      continue; // keeps recognizing beside the native view; may cancel it later
    }
    if (g.state == ACTIVE || g.state == BEGAN) {
      this->failHandler(g, /* cancelled */ true);
    }
  }
}

NativeGestureHandler *NativeGestureManager::handlerStillPending(int handlerTag, int generation, bool requireTouchDown) {
  auto *handler = this->findHandler(handlerTag);
  if (handler == nullptr || !handler->inSession || handler->suppressed || handler->state != BEGAN ||
      handler->pressGeneration != generation) {
    return nullptr; // another tap landed, or the gesture settled, meanwhile
  }
  if (requireTouchDown) {
    const auto *nodeCtx = this->sessionNodeOf(*handler);
    if (nodeCtx == nullptr || !nodeCtx->touchActive) {
      return nullptr; // the press already lifted
    }
  }
  return handler;
}

void NativeGestureManager::armTapWindow(NativeGestureHandler &handler) {
  if (instanceCapiOf(handler) == nullptr) {
    return; // nothing to post through, so the generation must not move
  }
  const int generation = ++handler.pressGeneration;
  const int handlerTag = handler.handlerTag;
  const auto delayMs = static_cast<uint64_t>(std::max(1.0, cfgNum(handler.config, "maxDelayMs", DEFAULT_MAX_DELAY_MS)));
  this->postDelayed(handler, delayMs, [handlerTag, generation](NativeGestureManager &self) {
    if (auto *h = self.handlerStillPending(handlerTag, generation, /* requireTouchDown */ false)) {
      self.failHandler(*h, /* cancelled */ false);
    }
  });
}

/** Pan activateAfterLongPress: upstream activates on a timer with the touch
 * still down and no movement at all, so the move gates alone never fire it. */
void NativeGestureManager::armPanLongPressTimer(NativeGestureHandler &handler) {
  const int generation = handler.pressGeneration;
  const int handlerTag = handler.handlerTag;
  const auto delayMs = static_cast<uint64_t>(std::max(1.0, cfgNum(handler.config, "activateAfterLongPress", 0)));
  this->postDelayed(handler, delayMs, [handlerTag, generation](NativeGestureManager &self) {
    if (auto *h = self.handlerStillPending(handlerTag, generation, /* requireTouchDown */ true)) {
      self.requestActivation(*h);
    }
  });
}

/** ArkUI fails a long press once the finger moves ~15px, a bound RNGH never
 * asked for, so this timer — not the accept — activates one, and owes RNGH's
 * own bounds the check. */
void NativeGestureManager::armLongPressTimer(NativeGestureHandler &handler) {
  const int generation = handler.pressGeneration;
  const int handlerTag = handler.handlerTag;
  const auto delayMs =
    static_cast<uint64_t>(std::max(1.0, cfgNum(handler.config, "minDurationMs", DEFAULT_LONG_PRESS_DURATION_MS)));
  this->postDelayed(handler, delayMs, [handlerTag, generation](NativeGestureManager &self) {
    auto *h = self.handlerStillPending(handlerTag, generation, /* requireTouchDown */ true);
    if (h == nullptr) {
      return;
    }
    if (h->pointerCount < cfgNum(h->config, "numberOfPointers", 1)) {
      // the count only rises on the move stream, so re-arm rather than
      // spend the timer on a late finger
      self.armLongPressTimer(*h);
      return;
    }
    if (self.cancelledByLeavingView(*h)) {
      // already dead by shouldCancelWhenOutside: settle, do not start
      self.failHandler(*h, /* cancelled */ true);
      return;
    }
    self.requestActivation(*h);
  });
}

void NativeGestureManager::armDurationTimer(NativeGestureHandler &handler) {
  if (instanceCapiOf(handler) == nullptr) {
    return; // nothing to post through, so the generation must not move
  }
  const int generation = ++handler.pressGeneration;
  const int handlerTag = handler.handlerTag;
  const auto durationMs =
    static_cast<uint64_t>(std::max(1.0, cfgNum(handler.config, "maxDurationMs", DEFAULT_MAX_DURATION_MS)));
  // requireTouchDown: once the press has lifted another timer owns the verdict
  this->postDelayed(handler, durationMs, [handlerTag, generation](NativeGestureManager &self) {
    if (auto *h = self.handlerStillPending(handlerTag, generation, /* requireTouchDown */ true)) {
      self.failHandler(*h, /* cancelled */ false);
    }
  });
}

bool NativeGestureManager::hasDeeperNativeViewInSession(const NativeGestureHandler &handler) const {
  auto instanceCAPI = instanceCapiOf(handler);
  if (instanceCAPI == nullptr) {
    return false;
  }
  for (const auto &[tag, other] : m_handlersByTag) {
    const auto &g = *other;
    if (&g == &handler || g.type != GestureType::NATIVE_VIEW || g.isScrollContainer || !g.inSession || g.suppressed ||
        g.viewTag == handler.viewTag) {
      continue;
    }
    if (isUnderView(*instanceCAPI, g.viewTag, handler.viewTag)) {
      return true;
    }
  }
  return false;
}

bool NativeGestureManager::buttonCanBegin(const NativeGestureHandler &button) const {
  // upstream's default when the component is gone
  const auto isExclusiveButton = [](const NativeGestureHandler &h) {
    auto component = std::dynamic_pointer_cast<RNGestureHandlerButtonComponentInstance>(componentOf(h));
    return component == nullptr || component->isExclusive();
  };
  const bool exclusive = isExclusiveButton(button);
  for (const auto &[tag, other] : m_handlersByTag) {
    const auto &pressed = *other;
    // upstream's touch responder: a button another finger holds. A button of
    // this very touch is still BEGAN, its activation waits one task.
    if (&pressed == &button || !pressed.isButton || pressed.viewTag == button.viewTag || !pressed.inSession ||
        pressed.suppressed || (pressed.state != ACTIVE && !pressed.held)) {
      continue;
    }
    if (exclusive || isExclusiveButton(pressed)) {
      return false;
    }
  }
  return true;
}

bool NativeGestureManager::isButtonOnOtherFinger(const NativeGestureHandler &a, const NativeGestureHandler &b) const {
  return (a.isButton || b.isButton) && !a.adopted && !b.adopted && a.viewTag != b.viewTag &&
         !this->isAncestorOrDescendantView(a, b.viewTag);
}

// --- Recognizer events ---

void NativeGestureManager::onNativeGestureCallback(ArkUI_GestureEvent *event, void *extraParams) {
  auto *handler = static_cast<NativeGestureHandler *>(extraParams);
  if (handler == nullptr || event == nullptr || handler->manager == nullptr) {
    return;
  }
  auto *self = handler->manager;
  if (handler->type == GestureType::FLING) {
    self->handleFlingPanEvent(*handler, event);
    return;
  }
  switch (OH_ArkUI_GestureEvent_GetActionType(event)) {
  case GESTURE_EVENT_ACTION_ACCEPT:
    self->handleRecognizerAccept(*handler, event);
    break;
  case GESTURE_EVENT_ACTION_UPDATE:
    self->handleRecognizerUpdate(*handler, event);
    break;
  case GESTURE_EVENT_ACTION_END:
    self->handleRecognizerFinish(*handler, /* cancelled */ false);
    break;
  case GESTURE_EVENT_ACTION_CANCEL:
    self->handleRecognizerFinish(*handler, /* cancelled */ true);
    break;
  default:
    break;
  }
}

/** BEGAN just-in-time: if the sentinels' events lost a race, a recognizer
 * event must not be dropped on the floor — the session opens here instead. */
void NativeGestureManager::ensureSessionFromRecognizerEvent(NativeGestureHandler &handler, ArkUI_GestureEvent *event) {
  if (handler.inSession) {
    return;
  }
#if RNGH_USE_COMMON_INTERFACE_FROM_RNSVG
  // the touch-down gate refused this touch; the shared node's recognizer
  // accepting anyway must not reopen it
  if (handler.svgRootTag != 0 && handler.svgMissed) {
    return;
  }
#endif
  this->refreshLayout(handler);
  const auto sample = sampleRawInputEvent(event);
  if (handler.state == ACTIVE) {
    this->endHandler(handler);
  }
  handler.suppressed = false;
  handler.recognizerAccepted = false;
  handler.streamingUpdates = false;
  handler.flingFired = false;
  handler.liftedWhileHeld = false;
  handler.adopted = false; // a recognizer event comes from the handler's own node
  handler.trackedTouches.clear();
  handler.state = UNDETERMINED;
  handler.pointerCount = std::max(1, sample.pointerCount);
  // this event can arrive after every finger is up while still listing them
  // all; the platform feed knows better, and upstream reports one
  const auto *sessionNode = this->sessionNodeOf(handler);
  if (sessionNode != nullptr && sessionNode->touchEventRegistered && sessionNode->platformFingers.empty()) {
    handler.pointerCount = 1;
  }
  handler.downX = handler.lastX = sample.x / handler.scale;
  handler.downY = handler.lastY = sample.y / handler.scale;
  handler.panOriginX = handler.panOriginY = 0;
  handler.panTranslationBeforeX = handler.panTranslationBeforeY = 0;
  handler.lastAbsX = sample.absoluteX / handler.scale;
  handler.lastAbsY = sample.absoluteY / handler.scale;
  const auto *panRawEvent = OH_ArkUI_GestureEvent_GetRawInputEvent(event);
  handler.panDownX = handler.lastAbsX;
  handler.panDownY = handler.lastAbsY;
  panTrackWindowPoint(panRawEvent, cfgBool(handler.config, PAN_AVERAGE_TOUCHES_KEY, false), handler.scale,
                      handler.panDownX, handler.panDownY);
  handler.panTrackX = handler.panDownX;
  handler.panTrackY = handler.panDownY;
  // the raw list's count, not the corrected one above: the tracker is
  // refreshed against that same raw list
  handler.panPointerCount = panRawEvent != nullptr
                              ? static_cast<int>(OH_ArkUI_PointerEvent_GetPointerCount(panRawEvent))
                              : handler.pointerCount;
  handler.downTime = std::chrono::steady_clock::now();
  handler.pressStart = handler.downTime;
  handler.pointerType = sample.pointerType;
  handler.velocityTracker.reset();
  handler.velocityTracker.add(handler.panTrackX, handler.panTrackY, sample.eventTimeNs);
  handler.velocityX = 0;
  handler.velocityY = 0;
  handler.tapCount = 0;
  handler.pressGeneration++;
  if (!cfgBool(handler.config, "enabled", true)) {
    return;
  }
  if (!this->passesHitSlop(handler, handler.downX, handler.downY)) {
    return;
  }
#if RNGH_USE_COMMON_INTERFACE_FROM_RNSVG
  if (handler.svgRootTag != 0 && !this->svgElementIsHit(handler, handler.downX, handler.downY)) {
    handler.svgMissed = true;
    return;
  }
#endif
  this->beginHandler(handler);
  // every finger left within the 1 ms sentinel: replay them for the stream
  if (sessionNode != nullptr && sessionNode->touchEventRegistered && sessionNode->platformFingers.empty() &&
      !sessionNode->liftedBeforeSession.empty()) {
    this->replayLiftedFingers(handler, sessionNode->liftedBeforeSession);
  }
}

void NativeGestureManager::handleRecognizerAccept(NativeGestureHandler &handler, ArkUI_GestureEvent *event) {
  this->ensureSessionFromRecognizerEvent(handler, event);
  if (!handler.inSession || handler.suppressed) {
    return;
  }
  handler.recognizerAccepted = true;
  if (handler.type == GestureType::PINCH || handler.type == GestureType::ROTATION) {
    const auto sample = sampleRawInputEvent(event);
    handler.lastValue = pinchOrRotationValue(handler, event);
    handler.lastValueTimeNs = sample.eventTimeNs;
    handler.lastVelocity = 0;
  }
  if (handler.type == GestureType::PAN) {
    this->evaluateMoveGates(handler);
    if (!panHasActivationGates(handler.config)) {
      this->requestActivation(handler);
    }
    return;
  }
  if (handler.type == GestureType::TAP) {
    const int targetTaps = static_cast<int>(cfgNum(handler.config, "numberOfTaps", 1));
    if (targetTaps > 1) {
      handler.tapCount++;
      if (handler.tapCount >= targetTaps) {
        this->requestActivation(handler);
      } else {
        this->armTapWindow(handler);
      }
      return;
    }
    if (this->deferTapBehindEarlierSibling(handler)) {
      return;
    }
  }
  this->requestActivation(handler);
}

/** Upstream lets the earlier-attached tap win a same-lift tie, so this one yields. */
bool NativeGestureManager::deferTapBehindEarlierSibling(NativeGestureHandler &handler) {
  bool earlierPending = false;
  for (auto &[tag, other] : m_handlersByTag) {
    auto &g = *other;
    if (&g == &handler || g.type != GestureType::TAP || g.node != handler.node || g.handlerTag >= handler.handlerTag ||
        !g.inSession || g.suppressed || g.state != BEGAN || g.recognizerAccepted || this->areSimultaneous(g, handler)) {
      continue;
    }
    earlierPending = true;
    break;
  }
  if (!earlierPending) {
    return false;
  }
  const int handlerTag = handler.handlerTag;
  const int generation = handler.pressGeneration;
  return this->postDelayed(handler, TAP_TIE_BREAK_MS, [handlerTag, generation](NativeGestureManager &self) {
    if (auto *h = self.handlerStillPending(handlerTag, generation, /* requireTouchDown */ false)) {
      self.requestActivation(*h);
    }
  });
}

void NativeGestureManager::handleRecognizerUpdate(NativeGestureHandler &handler, ArkUI_GestureEvent *event) {
  // Gates evaluated from the pan's OWN stream too: a scroll winning the
  // exclusive race may leave the recognizer shielded but not the sentinels,
  // and the pan would go silent.
  if (handler.type == GestureType::PAN && handler.inSession && !handler.suppressed && handler.state == BEGAN) {
    const auto sample = sampleRawInputEvent(event);
    if (sample.pointerCount > 0) {
      handler.lastX = sample.x / handler.scale;
      handler.lastY = sample.y / handler.scale;
      handler.lastAbsX = sample.absoluteX / handler.scale;
      handler.lastAbsY = sample.absoluteY / handler.scale;
      this->refreshPanTracking(handler, OH_ArkUI_GestureEvent_GetRawInputEvent(event));
      handler.pointerCount = sample.pointerCount;
      trackVelocity(handler, sample.eventTimeNs);
    }
    this->evaluateMoveGates(handler);
  }
  if (!handler.streamingUpdates || handler.suppressed) {
    return;
  }
  if (handler.type == GestureType::PINCH || handler.type == GestureType::ROTATION) {
    const auto sample = sampleRawInputEvent(event);
    const double value = pinchOrRotationValue(handler, event);
    const auto dtNs = sample.eventTimeNs - handler.lastValueTimeNs;
    if (dtNs > 0) {
      handler.lastVelocity = (value - handler.lastValue) / (static_cast<double>(dtNs) / NANOSECONDS_PER_SECOND);
      handler.lastValue = value;
      handler.lastValueTimeNs = sample.eventTimeNs;
    }
  }
  auto payload = buildPayload(*handler.spec, handler.config, handler.handlerTag, handler.viewTag, ACTIVE, NO_OLD_STATE,
                              event, handler.lastVelocity, handler.pressStart, handler.scale);
  if (handler.type == GestureType::PAN) {
    // from the tracker, or this stream follows a different finger than
    // the END payload closing the same gesture
    if (const auto *rawInputEvent = OH_ArkUI_GestureEvent_GetRawInputEvent(event); rawInputEvent != nullptr) {
      this->refreshPanTracking(handler, rawInputEvent);
      payload["translationX"] = panTranslationX(handler);
      payload["translationY"] = panTranslationY(handler);
    }
    // ArkUI's own velocity is in the view's local space, so a scaled view
    // would report the finger slower than it moves
    if (const auto sample = sampleRawInputEvent(event); sample.pointerCount > 0) {
      trackVelocity(handler, sample.eventTimeNs);
    }
    payload["velocityX"] = handler.velocityX;
    payload["velocityY"] = handler.velocityY;
  }
  this->emitEvent(handler, "onGestureHandlerEvent", std::move(payload));
}

void NativeGestureManager::handleRecognizerFinish(NativeGestureHandler &handler, const bool cancelled) {
  if (handler.suppressed) {
    return;
  }
  if (handler.state == ACTIVE) {
    if (cancelled) {
      this->failHandler(handler, /* cancelled */ true);
    } else {
      this->endHandler(handler);
    }
    return;
  }
  if (handler.held) {
    if (cancelled) {
      this->failHandler(handler, /* cancelled */ true);
      return;
    }
    // the recognizer ended under a parked handler (the lift): upstream
    // keeps the waiter awaiting and, if its target then fails, activates
    // and ends it - failing it here would leave nobody to release
    handler.liftedWhileHeld = true;
    return;
  }
  if (handler.state == BEGAN) {
    this->failHandler(handler, cancelled);
  }
}

void NativeGestureManager::handleFlingPanEvent(NativeGestureHandler &handler, ArkUI_GestureEvent *event) {
  const auto action = OH_ArkUI_GestureEvent_GetActionType(event);
  if (action == GESTURE_EVENT_ACTION_ACCEPT) {
    this->ensureSessionFromRecognizerEvent(handler, event);
  }
  if (!handler.inSession || handler.suppressed) {
    return;
  }
  if (action == GESTURE_EVENT_ACTION_ACCEPT) {
    handler.recognizerAccepted = true;
    handler.flingFired = false;
    handler.flingDeadline = handler.downTime + std::chrono::milliseconds(static_cast<int64_t>(cfgNum(
                                                 handler.config, "maxDurationMs", DEFAULT_FLING_MAX_DURATION_MS)));
    return;
  }
  if (action == GESTURE_EVENT_ACTION_END || action == GESTURE_EVENT_ACTION_CANCEL) {
    if (!handler.flingFired && handler.state == BEGAN) {
      this->failHandler(handler, action == GESTURE_EVENT_ACTION_CANCEL);
    }
    return;
  }
  if (action != GESTURE_EVENT_ACTION_UPDATE) {
    return;
  }
  if (handler.flingFired || handler.state != BEGAN || std::chrono::steady_clock::now() > handler.flingDeadline) {
    return;
  }
  const double velocityX = OH_ArkUI_PanGesture_GetVelocityX(event) / handler.scale;
  const double velocityY = OH_ArkUI_PanGesture_GetVelocityY(event) / handler.scale;
  if (std::hypot(velocityX, velocityY) < cfgNum(handler.config, "minVelocity", DEFAULT_FLING_MIN_VELOCITY)) {
    return;
  }
  if (!flingDirectionMatches(static_cast<int>(cfgNum(handler.config, "direction", 0)), velocityX, velocityY)) {
    return;
  }
  handler.flingFired = true;
  this->requestActivation(handler);
}

// --- Gates ---

bool NativeGestureManager::passesHitSlop(const NativeGestureHandler &handler, double x, double y) const {
  const auto *slop = handler.config.isObject() ? handler.config.get_ptr("hitSlop") : nullptr;
  if (slop == nullptr || slop->isNull()) {
    return true;
  }
  const SlopInsets insets = hitSlopInsets(handler.config);
  if (handler.width <= 0 || handler.height <= 0) {
    return true; // unmeasured frame — nothing to judge against
  }
  // touches outside the view reach this node only because
  // updateResponseRegion expanded NODE_RESPONSE_REGION to cover the slop
  return insets.contains(x, y, handler.width, handler.height);
}

/** The breach is a CANCELLATION, not a failure, and "outside" is judged
 * against the hitSlop-adjusted rect. */
bool NativeGestureManager::cancelledByLeavingView(const NativeGestureHandler &handler) const {
  if (handler.width <= 0 || handler.height <= 0 ||
      !cfgBool(handler.config, "shouldCancelWhenOutside", handler.spec->defaultShouldCancelWhenOutside())) {
    return false;
  }
  return !hitSlopInsets(handler.config).contains(handler.lastX, handler.lastY, handler.width, handler.height);
}

void NativeGestureManager::evaluateMoveGates(NativeGestureHandler &handler) {
  if (handler.state != BEGAN && handler.state != ACTIVE) {
    return;
  }
  const auto &config = handler.config;
  // Pan gates off the same expression it reports. Tap and LongPress keep
  // ArkUI's averaged pick: nominating the newest finger would fail a
  // two-finger tap on maxDist as soon as the fingers spread.
  const bool isPan = handler.type == GestureType::PAN;
  const double dx = isPan ? panTranslationX(handler) : handler.lastX - handler.downX;
  const double dy = isPan ? panTranslationY(handler) : handler.lastY - handler.downY;
  const double distSq = dx * dx + dy * dy;

  if (this->cancelledByLeavingView(handler)) {
    this->failHandler(handler, /* cancelled */ true);
    return;
  }

  // bounded for as long as it lasts, unlike the start gates below
  if (handler.type == GestureType::LONG_PRESS) {
    const double maxDist = cfgNum(config, "maxDist", DEFAULT_LONG_PRESS_MAX_DIST_VP);
    if (maxDist >= 0 && distSq > maxDist * maxDist) {
      this->failHandler(handler, /* cancelled */ handler.state == ACTIVE);
      return;
    }
  }

  if (handler.state != BEGAN) {
    return;
  }

  switch (handler.type) {
  case GestureType::TAP: {
    const double maxDist = cfgNum(config, "maxDist", -1);
    const double maxDeltaX = cfgNum(config, "maxDeltaX", -1);
    const double maxDeltaY = cfgNum(config, "maxDeltaY", -1);
    if ((maxDist >= 0 && distSq > maxDist * maxDist) || (maxDeltaX >= 0 && std::abs(dx) > maxDeltaX) ||
        (maxDeltaY >= 0 && std::abs(dy) > maxDeltaY)) {
      this->failHandler(handler, /* cancelled */ false);
      return;
    }
    // armDurationTimer owns this deadline; here it just resolves sooner
    if (msSince(handler.downTime) > cfgNum(config, "maxDurationMs", DEFAULT_MAX_DURATION_MS)) {
      this->failHandler(handler, /* cancelled */ false);
    }
    break;
  }
  case GestureType::PAN: {
    const double maxPointers = cfgNum(config, "maxPointers", -1);
    if (maxPointers > 0 && handler.pointerCount > maxPointers) {
      this->failHandler(handler, /* cancelled */ false);
      return;
    }
    if (panFailOffsetsBreached(config, dx, dy)) {
      this->failHandler(handler, /* cancelled */ false);
      return;
    }
    // an adopted pan has no recognizer verdict to wait for
    if (!handler.recognizerAccepted && !handler.adopted) {
      return;
    }
    if (this->panActivationGatesSatisfied(handler, dx, dy)) {
      this->requestActivation(handler);
    }
    break;
  }
  default:
    break;
  }
}

/** Shared with the scroll judge, which asks about the sample BEFORE the
 * scroll's own threshold crossing. */
bool NativeGestureManager::panActivationGatesSatisfied(const NativeGestureHandler &handler, double dx,
                                                       double dy) const {
  const auto &config = handler.config;
  if (cfgBool(config, "manualActivation", false)) {
    return false;
  }
  if (panFailOffsetsBreached(config, dx, dy)) {
    return false;
  }
  const double activeXStart = cfgNum(config, "activeOffsetXStart", NAN);
  const double activeXEnd = cfgNum(config, "activeOffsetXEnd", NAN);
  const double activeYStart = cfgNum(config, "activeOffsetYStart", NAN);
  const double activeYEnd = cfgNum(config, "activeOffsetYEnd", NAN);
  const bool hasActiveOffsets =
    !std::isnan(activeXStart) || !std::isnan(activeXEnd) || !std::isnan(activeYStart) || !std::isnan(activeYEnd);
  // NAN, not -1: upstream compares magnitudes, so a negative floor is a gate
  const double minVelocity = cfgNum(config, "minVelocity", NAN);
  const double minVelocityX = cfgNum(config, "minVelocityX", NAN);
  const double minVelocityY = cfgNum(config, "minVelocityY", NAN);
  const bool hasVelocityGate = !std::isnan(minVelocity) || !std::isnan(minVelocityX) || !std::isnan(minVelocityY);
  bool satisfied;
  if (hasActiveOffsets) {
    satisfied = (!std::isnan(activeXStart) && dx < activeXStart) || (!std::isnan(activeXEnd) && dx > activeXEnd) ||
                (!std::isnan(activeYStart) && dy < activeYStart) || (!std::isnan(activeYEnd) && dy > activeYEnd);
  } else if (cfgHas(config, "minDist") || !hasVelocityGate) {
    const double minDist = cfgNum(config, "minDist", DEFAULT_PAN_MIN_DIST_VP);
    satisfied = dx * dx + dy * dy >= minDist * minDist;
  } else {
    // a velocity floor REPLACES the default minDist rather than adding to
    // it, or any drag meets the slop and the pan activates however slowly
    satisfied = false;
  }
  if ((!std::isnan(minVelocity) && std::hypot(handler.velocityX, handler.velocityY) >= std::abs(minVelocity)) ||
      (!std::isnan(minVelocityX) && std::abs(handler.velocityX) >= std::abs(minVelocityX)) ||
      (!std::isnan(minVelocityY) && std::abs(handler.velocityY) >= std::abs(minVelocityY))) {
    satisfied = true;
  }
  const double afterLongPress = cfgNum(config, "activateAfterLongPress", -1);
  if (afterLongPress >= 0 && msSince(handler.downTime) < afterLongPress) {
    satisfied = false;
  }
  return satisfied;
}

} // namespace rnoh
