/*
 * Copyright (c) 2026 Huawei Device Co., Ltd. All rights reserved
 * Use of this source code is governed by a MIT license that can be
 * found in the LICENSE file.
 */
/** Core: the ArkTS message pipeline, attach and teardown, state emission. */
#include "NativeGestureManager.h"
#include "RNOH/RNInstanceCAPI.h"
#include "ScrollFramesHold.h"
#include "native/GestureConfig.h"
#include "native/PointerSampling.h"
#include "native/RecognizerSpec.h"
#include <algorithm>
#include <arkui/native_node.h>
#include <glog/logging.h>
#include <memory>
#include <string_view>
#if RNGH_USE_COMMON_INTERFACE_FROM_RNSVG
#include "SvgHost.h"
#include "componentInstances/RNSVGSvgViewComponentInstance.h"
#endif

namespace rnoh {

std::unordered_map<ArkUI_NodeHandle, NativeGestureManager *> NativeGestureManager::s_managerByNode{};
std::unordered_map<ArkUI_NodeHandle, NativeGestureManager *> NativeGestureManager::s_managerByScrollNode{};
std::unordered_set<ArkUI_GestureRecognizer *> NativeGestureManager::s_ownedRecognizers{};
std::unordered_map<ArkUI_GestureRecognizer *, NodeContext *> NativeGestureManager::s_nodeCtxByRecognizer{};

// --- shared helpers ---

std::shared_ptr<RNInstanceCAPI> NativeGestureManager::instanceCapiOf(const NativeGestureHandler &handler) {
  return std::dynamic_pointer_cast<RNInstanceCAPI>(handler.instance.lock());
}

std::shared_ptr<ComponentInstance> NativeGestureManager::componentOf(const NativeGestureHandler &handler) {
  const auto instanceCAPI = instanceCapiOf(handler);
  return instanceCAPI != nullptr ? instanceCAPI->findComponentInstanceByTag(handler.viewTag) : nullptr;
}

bool NativeGestureManager::isUnderView(RNInstanceCAPI &instanceCAPI, int viewTag, int ancestorViewTag) {
  auto componentInstance = instanceCAPI.findComponentInstanceByTag(viewTag);
  auto ancestor = componentInstance != nullptr ? componentInstance->getParent().lock() : nullptr;
  while (ancestor != nullptr) {
    if (ancestor->getTag() == ancestorViewTag) {
      return true;
    }
    ancestor = ancestor->getParent().lock();
  }
  return false;
}

/** The config and the relation tags it carries. */
static void setConfig(NativeGestureHandler &handler, const folly::dynamic &payload) {
  handler.config = payload["config"].isObject() ? payload["config"] : folly::dynamic::object();
  handler.waitFor = cfgTags(handler.config, "waitFor");
  handler.simultaneousWith = cfgTags(handler.config, "simultaneousHandlers");
  handler.blocks = cfgTags(handler.config, "blocksHandlers");
}

// --- Messages ---

void NativeGestureManager::handleArkTSMessage(const Context &ctx) {
  if (ctx.messageName == "RNGH::NATIVE_GH_ATTACH") {
    this->onAttach(ctx);
  } else if (ctx.messageName == "RNGH::NATIVE_GH_UPDATE") {
    this->onUpdate(ctx);
  } else if (ctx.messageName == "RNGH::NATIVE_GH_DROP") {
    this->onDrop(ctx);
  } else if (ctx.messageName == "RNGH::NATIVE_GH_SET_STATE") {
    this->onSetState(ctx);
  } else if (ctx.messageName == "RNGH::NATIVE_RESPONDER_BLOCKED") {
    this->onNativeResponderBlocked(ctx);
  }
}

NativeGestureManager::~NativeGestureManager() {
  for (auto &[tag, handler] : m_handlersByTag) {
    this->detachAndDisposeRecognizer(*handler);
  }
  // Map bookkeeping only: the nodes may already be gone, and a dangling
  // interrupter answers CONTINUE once its entry is erased.
  for (auto &[node, guard] : m_scrollGuards) {
    s_managerByScrollNode.erase(node);
  }
  for (auto &[node, ctx] : m_nodes) {
    s_managerByNode.erase(node);
  }
}

void NativeGestureManager::onAttach(const Context &ctx) {
  const auto &handlerNameValue = ctx.messagePayload["handlerName"];
  const std::string_view handlerName =
    handlerNameValue.isString() ? std::string_view(handlerNameValue.getString()) : std::string_view();
  const auto *spec = findRecognizerSpec(handlerName);
  if (spec == nullptr) {
    LOG(ERROR) << "RNGH::NativeGestureManager — unsupported handlerName: " << handlerName;
    return;
  }
  auto handler = std::make_unique<NativeGestureHandler>();
  handler->handlerTag = asInt(ctx.messagePayload["handlerTag"], 0);
  handler->attachSeq = ++m_attachSeq;
  handler->viewTag = asInt(ctx.messagePayload["viewTag"], 0);
  handler->actionType = asInt(ctx.messagePayload["actionType"], 0);
  handler->type = spec->type();
  handler->spec = spec;
  setConfig(*handler, ctx.messagePayload);
  handler->instance = ctx.rnInstance;
  handler->manager = this;

  // a detector whose view changes re-attaches under the same tag, with no
  // DROP in between
  auto existingIt = m_handlersByTag.find(handler->handlerTag);
  if (existingIt != m_handlersByTag.end()) {
    this->retireHandler(*existingIt->second);
  }
  auto it = m_handlersByTag.insert_or_assign(handler->handlerTag, std::move(handler)).first;
  this->tryAttach(*it->second);
}

/** An RNSVG shape owns no ArkUI node - it is drawn by the outermost <Svg>, so
 * that view hosts the handler: node and frame. RNOH creates the children first;
 * inside that window there is no host yet and the attach retry waits it out. */
static ComponentInstance::Shared arkUINodeHostOf(const ComponentInstance::Shared &componentInstance) {
#if RNGH_USE_COMMON_INTERFACE_FROM_RNSVG
  if (dynamic_cast<svg::SvgHost *>(componentInstance.get()) == nullptr ||
      std::dynamic_pointer_cast<svg::RNSVGSvgViewComponentInstance>(componentInstance) != nullptr) {
    return componentInstance;
  }
  ComponentInstance::Shared outermostSvg = nullptr;
  for (auto parent = componentInstance->getParent().lock(); parent != nullptr; parent = parent->getParent().lock()) {
    if (std::dynamic_pointer_cast<svg::RNSVGSvgViewComponentInstance>(parent) != nullptr) {
      outermostSvg = parent;
    }
  }
  return outermostSvg;
#else
  return componentInstance;
#endif
}

void NativeGestureManager::tryAttach(NativeGestureHandler &handler) {
  if (handler.instance.lock() == nullptr) {
    return;
  }
  auto instanceCAPI = instanceCapiOf(handler);
  if (instanceCAPI == nullptr) {
    LOG(ERROR) << "RNGH::NativeGestureManager — expected RNInstanceCAPI";
    return;
  }
  auto componentInstance = instanceCAPI->findComponentInstanceByTag(handler.viewTag);
  auto host = componentInstance != nullptr ? arkUINodeHostOf(componentInstance) : nullptr;
  if (host == nullptr) {
    if (++handler.attachRetries == ATTACH_RETRY_SLOW_AFTER) {
      LOG(WARNING) << "RNGH::NativeGestureManager — still no attachable component instance for viewTag "
                   << handler.viewTag << " after " << ATTACH_RETRY_SLOW_AFTER
                   << " retries, still waiting on handlerTag " << handler.handlerTag;
    }
    const auto retryDelayMs =
      handler.attachRetries < ATTACH_RETRY_SLOW_AFTER ? ATTACH_RETRY_DELAY_MS : ATTACH_RETRY_SLOW_DELAY_MS;
    const int handlerTag = handler.handlerTag;
    this->postDelayed(handler, retryDelayMs, [handlerTag](NativeGestureManager &self) {
      auto it = self.m_handlersByTag.find(handlerTag);
      if (it == self.m_handlersByTag.end() || it->second->node != nullptr) {
        return;
      }
      self.tryAttach(*it->second);
    });
    return;
  }

#if RNGH_USE_COMMON_INTERFACE_FROM_RNSVG
  handler.svgRootTag = host != componentInstance ? host->getTag() : 0;
#endif
  const auto metrics = host->getLayoutMetrics();
  handler.scale = metrics.pointScaleFactor > 0 ? metrics.pointScaleFactor : 1;
  handler.width = metrics.frame.size.width;
  handler.height = metrics.frame.size.height;
  handler.node = host->getLocalRootArkUINode().getArkUINodeHandle();
  handler.isScrollContainer =
    handler.type == GestureType::NATIVE_VIEW && componentInstance->getComponentName() == "ScrollView";
  handler.isTextView = handler.type == GestureType::NATIVE_VIEW && componentInstance->getComponentName() == "Paragraph";
  handler.isTextInput =
    handler.type == GestureType::NATIVE_VIEW && componentInstance->getComponentName() == "TextInput";
  handler.isButton =
    handler.type == GestureType::NATIVE_VIEW && componentInstance->getComponentName() == "RNGestureHandlerButton";

  auto nodeIt = m_nodes.find(handler.node);
  if (nodeIt != m_nodes.end() && nodeIt->second->component.lock() != host) {
    // a reused handle still carries a dead view's recognizers: close it first
    this->discardStaleNodeContext(*nodeIt->second, handler.viewTag);
    nodeIt = m_nodes.end();
  }
  if (nodeIt == m_nodes.end()) {
    auto nodeCtx = std::make_unique<NodeContext>();
    nodeCtx->manager = this;
    nodeCtx->node = handler.node;
    nodeCtx->viewTag = host->getTag();
    nodeCtx->component = host;
    auto *gestureAPI = getGestureAPI();
    if (gestureAPI != nullptr) {
      // the sentinels go in first; handler recognizers join in finishAttach
      nodeCtx->group = gestureAPI->createGroupGesture(PARALLEL_GROUP);
      nodeCtx->sentinelPress = gestureAPI->createLongPressGesture(1, /* repeat */ false, SENTINEL_PRESS_DURATION_MS);
      gestureAPI->setGestureEventTarget(
        nodeCtx->sentinelPress, GESTURE_EVENT_ACTION_ACCEPT | GESTURE_EVENT_ACTION_END | GESTURE_EVENT_ACTION_CANCEL,
        nodeCtx.get(), NativeGestureManager::onSentinelPressEvent);
      gestureAPI->addChildGesture(nodeCtx->group, nodeCtx->sentinelPress);
      nodeCtx->sentinelPan =
        gestureAPI->createPanGesture(1, GESTURE_DIRECTION_ALL, SENTINEL_PAN_DISTANCE_VP * handler.scale);
      gestureAPI->setGestureEventTarget(nodeCtx->sentinelPan,
                                        GESTURE_EVENT_ACTION_ACCEPT | GESTURE_EVENT_ACTION_UPDATE |
                                          GESTURE_EVENT_ACTION_END | GESTURE_EVENT_ACTION_CANCEL,
                                        nodeCtx.get(), NativeGestureManager::onSentinelPanEvent);
      gestureAPI->addChildGesture(nodeCtx->group, nodeCtx->sentinelPan);
      gestureAPI->addGestureToNode(handler.node, nodeCtx->group, PARALLEL, NORMAL_GESTURE_MASK);
      s_ownedRecognizers.insert(nodeCtx->group);
      s_ownedRecognizers.insert(nodeCtx->sentinelPress);
      s_ownedRecognizers.insert(nodeCtx->sentinelPan);
      for (auto *r : {nodeCtx->group, nodeCtx->sentinelPress, nodeCtx->sentinelPan}) {
        s_nodeCtxByRecognizer[r] = nodeCtx.get();
      }
    }
    // A second NODE_TOUCH_EVENT receiver would replace RNOH's user data and
    // crash its handler, so nodes RNOH drives keep the pan-sentinel feed.
    const auto componentName = componentInstance->getComponentName();
    const bool rnohOwnsTouchStream = componentName == "ScrollView" || componentName == "RootView" ||
                                     componentName == "ModalHostView" ||
                                     !componentInstance->getUIInputEventHandler().expired();
    auto *nodeAPI = getNodeAPI();
    if (nodeAPI != nullptr && !rnohOwnsTouchStream) {
      const auto status = nodeAPI->registerNodeEvent(handler.node, NODE_TOUCH_EVENT, 0, nullptr);
      nodeCtx->touchEventRegistered = status == ARKUI_ERROR_CODE_NO_ERROR;
      if (nodeCtx->touchEventRegistered) {
        nodeAPI->addNodeEventReceiver(handler.node, NativeGestureManager::onNodeTouchEvent);
      } else {
        LOG(WARNING) << "RNGH::NativeGestureManager — NODE_TOUCH_EVENT not registered (status=" << status
                     << ", viewTag=" << handler.viewTag << "); touch events fall back to the pan sentinel";
      }
    }
    nodeIt = m_nodes.emplace(handler.node, std::move(nodeCtx)).first;
    s_managerByNode[handler.node] = this;
  }
  // upstream delivers a node's handlers in attach order; retries must not reorder them
  auto &handlers = nodeIt->second->handlers;
  handlers.insert(std::upper_bound(handlers.begin(), handlers.end(), &handler,
                                   [](const NativeGestureHandler *a, const NativeGestureHandler *b) {
                                     return a->attachSeq < b->attachSeq;
                                   }),
                  &handler);

  this->guardAncestorScrollsWithRetry(handler.handlerTag, ANCESTOR_SCROLL_RETRY_COUNT);
  this->guardDescendantScrolls(handler);
  this->finishAttach(handler);
  this->applyHitSlopRegionWithRetry(handler.handlerTag, HIT_SLOP_RETRY_COUNT);
}

void NativeGestureManager::finishAttach(NativeGestureHandler &handler) {
  if (!handler.spec->hasRecognizer()) {
    return;
  }
  auto *gestureAPI = getGestureAPI();
  if (gestureAPI == nullptr) {
    LOG(ERROR) << "RNGH::NativeGestureManager — ArkUI_NativeGestureAPI_1 unavailable";
    return;
  }
  handler.recognizer = handler.spec->createRecognizer(gestureAPI, handler.config, handler.scale);
  if (handler.recognizer == nullptr) {
    LOG(ERROR) << "RNGH::NativeGestureManager — failed to create recognizer for handlerTag " << handler.handlerTag;
    return;
  }
  gestureAPI->setGestureEventTarget(handler.recognizer, handler.spec->actionMask(), &handler,
                                    NativeGestureManager::onNativeGestureCallback);
  // never addGestureToNode directly: only the first node-level recognizer
  // would get callbacks
  auto nodeIt = m_nodes.find(handler.node);
  if (nodeIt != m_nodes.end() && nodeIt->second->group != nullptr) {
    gestureAPI->addChildGesture(nodeIt->second->group, handler.recognizer);
    // ArkUI wires up the children's event targets when the group is added
    // to the node, so a later child recognizes but never calls back
    gestureAPI->removeGestureFromNode(handler.node, nodeIt->second->group);
    gestureAPI->addGestureToNode(handler.node, nodeIt->second->group, PARALLEL, NORMAL_GESTURE_MASK);
    s_ownedRecognizers.insert(handler.recognizer);
  }
}

void NativeGestureManager::onUpdate(const Context &ctx) {
  auto it = m_handlersByTag.find(asInt(ctx.messagePayload["handlerTag"], 0));
  if (it == m_handlersByTag.end()) {
    return;
  }
  auto &handler = *it->second;
  const auto oldParams = handler.spec->recognizerParams(handler.config);
  setConfig(handler, ctx.messagePayload);
  const bool needsRecreate = oldParams != handler.spec->recognizerParams(handler.config);
  if (!cfgBool(handler.config, "enabled", true) && (handler.state == BEGAN || handler.state == ACTIVE)) {
    this->failHandler(handler, /* cancelled */ true);
  }
  if (handler.node != nullptr) {
    this->applyHitSlopRegionWithRetry(handler.handlerTag, HIT_SLOP_RETRY_COUNT);
  }
  if (!needsRecreate || handler.recognizer == nullptr) {
    return;
  }
  // ArkUI recognizers are configured at creation time only
  auto *api = getGestureAPI();
  if (api != nullptr && handler.node != nullptr) {
    auto nodeIt = m_nodes.find(handler.node);
    if (nodeIt != m_nodes.end() && nodeIt->second->group != nullptr) {
      api->removeChildGesture(nodeIt->second->group, handler.recognizer);
    }
    s_ownedRecognizers.erase(handler.recognizer);
    api->dispose(handler.recognizer);
    handler.recognizer = nullptr;
    this->finishAttach(handler);
  }
}

void NativeGestureManager::onDrop(const Context &ctx) {
  auto it = m_handlersByTag.find(asInt(ctx.messagePayload["handlerTag"], 0));
  if (it == m_handlersByTag.end()) {
    return;
  }
  this->retireHandler(*it->second);
  m_handlersByTag.erase(it);
}

void NativeGestureManager::retireHandler(NativeGestureHandler &handler) {
  // the terminal emission closes the JS side and releases the RN-touch lock,
  // which must not stay stuck for the rest of the app
  this->failHandler(handler, /* cancelled */ true);
  // after the fail, which can hold the frames again for a gated scroll
  if (handler.isScrollContainer) {
    this->setScrollFramesHeld(handler, false);
  }
  this->detachAndDisposeRecognizer(handler);
}

/** The StateManager's verdicts. */
void NativeGestureManager::onSetState(const Context &ctx) {
  auto *handler = this->findHandler(asInt(ctx.messagePayload["handlerTag"], 0));
  if (handler == nullptr) {
    return;
  }
  const int newState = asInt(ctx.messagePayload["state"], -1);
  switch (newState) {
  case BEGAN:
    if (!handler->inSession) {
      // waiters compare their target's END against it
      handler->downTime = std::chrono::steady_clock::now();
      this->beginHandler(*handler);
    }
    break;
  case ACTIVE:
    this->requestActivation(*handler, /* fromStateManager */ true);
    break;
  case END:
    if (handler->held) {
      // end() on a parked handler: upstream moves it to END without
      // a word and, once its target fails, makeActive sends the
      // synthetic ACTIVE -> END - the same release a lift gets
      handler->liftedWhileHeld = true;
      break;
    }
    // honoured from BEGAN as well, and a gesture that ends has
    // SUCCEEDED — failing here would release its waiters, not cancel
    if (handler->state == ACTIVE || (handler->state == BEGAN && handler->inSession && !handler->suppressed)) {
      this->endHandler(*handler);
    } else {
      this->failHandler(*handler, /* cancelled */ false);
    }
    break;
  case FAILED:
  case CANCELLED:
    this->failHandler(*handler, /* cancelled */ newState == CANCELLED);
    break;
  default:
    break;
  }
}

/** The view whose node carries the handler's recognizers: for a shape that
 * is its <Svg>, which can outlive the shape. */
static int nodeOwnerTag(const NativeGestureHandler &handler) {
#if RNGH_USE_COMMON_INTERFACE_FROM_RNSVG
  if (handler.svgRootTag != 0) {
    return handler.svgRootTag;
  }
#endif
  return handler.viewTag;
}

void NativeGestureManager::detachAndDisposeRecognizer(NativeGestureHandler &handler) {
  auto *gestureAPI = getGestureAPI();
  if (handler.recognizer != nullptr && gestureAPI != nullptr) {
    // Only while the component is alive: RN tears the native views down
    // before the DROP arrives, and touching a freed node's gesture
    // structures is a native crash.
    const auto instanceCAPI = instanceCapiOf(handler);
    const bool componentAlive =
      instanceCAPI != nullptr && instanceCAPI->findComponentInstanceByTag(nodeOwnerTag(handler)) != nullptr;
    auto nodeIt = m_nodes.find(handler.node);
    if (componentAlive && nodeIt != m_nodes.end() && nodeIt->second->group != nullptr) {
      gestureAPI->removeChildGesture(nodeIt->second->group, handler.recognizer);
    }
    s_ownedRecognizers.erase(handler.recognizer);
    gestureAPI->dispose(handler.recognizer);
    handler.recognizer = nullptr;
  }
  this->removeHandlerFromNode(handler);
}

void NativeGestureManager::discardStaleNodeContext(NodeContext &nodeCtx, int newViewTag) {
  const ArkUI_NodeHandle node = nodeCtx.node;
  LOG(WARNING) << "RNGH::NativeGestureManager — node handle " << node << " reused: the context of viewTag "
               << nodeCtx.viewTag << " (" << nodeCtx.handlers.size()
               << " handlers, never dropped) is discarded for viewTag " << newViewTag;
  // by tag: a JS callback may drop a handler mid-loop
  std::vector<int> tags;
  tags.reserve(nodeCtx.handlers.size());
  for (const auto *h : nodeCtx.handlers) {
    tags.push_back(h->handlerTag);
  }
  for (int tag : tags) {
    auto *handler = this->findHandler(tag);
    if (handler == nullptr || handler->node != node) {
      continue;
    }
    this->failHandler(*handler, /* cancelled */ true);
    this->releaseScrollGuards(*handler);
    if (handler->recognizer != nullptr) {
      // its node is gone: never disposed
      s_ownedRecognizers.erase(handler->recognizer);
      handler->recognizer = nullptr;
    }
    handler->node = nullptr;
  }
  for (auto *recognizer : {nodeCtx.group, nodeCtx.sentinelPress, nodeCtx.sentinelPan}) {
    s_ownedRecognizers.erase(recognizer);
    s_nodeCtxByRecognizer.erase(recognizer);
  }
  s_managerByNode.erase(node);
  m_nodes.erase(node);
}

/** Map bookkeeping only: a leftover interrupter just answers CONTINUE. */
void NativeGestureManager::releaseScrollGuards(NativeGestureHandler &handler) {
  for (auto guardedNode : handler.guardedScrollNodes) {
    auto guardIt = m_scrollGuards.find(guardedNode);
    if (guardIt == m_scrollGuards.end()) {
      continue;
    }
    if (--guardIt->second.refCount <= 0) {
      s_managerByScrollNode.erase(guardedNode);
      m_scrollGuards.erase(guardIt);
    }
  }
  handler.guardedScrollNodes.clear();
}

void NativeGestureManager::removeHandlerFromNode(NativeGestureHandler &handler) {
  this->releaseScrollGuards(handler);

  if (handler.node == nullptr) {
    return;
  }
  auto nodeIt = m_nodes.find(handler.node);
  if (nodeIt != m_nodes.end()) {
    NodeContext &nodeCtx = *nodeIt->second;
    auto &list = nodeCtx.handlers;
    list.erase(std::remove(list.begin(), list.end(), &handler), list.end());
    if (!list.empty()) {
      // the departing handler may have been the one wanting the region
      this->updateResponseRegion(nodeCtx);
    } else {
      // with the component gone the recognizers are leaked on purpose,
      // rather than risking a dead ArkUI_NodeHandle
      const auto instanceCAPI = instanceCapiOf(handler);
      const bool componentAlive =
        instanceCAPI != nullptr && instanceCAPI->findComponentInstanceByTag(nodeOwnerTag(handler)) != nullptr;
      auto *gestureAPI = getGestureAPI();
      auto *nodeAPI = getNodeAPI();
      if (componentAlive && nodeAPI != nullptr && nodeCtx.responseRegionExpanded) {
        // the view outlives its handlers
        nodeAPI->resetAttribute(handler.node, NODE_RESPONSE_REGION);
      }
      for (auto *recognizer : {nodeCtx.group, nodeCtx.sentinelPress, nodeCtx.sentinelPan}) {
        s_ownedRecognizers.erase(recognizer);
      }
      if (componentAlive && gestureAPI != nullptr && nodeCtx.group != nullptr) {
        for (auto *sentinel : {nodeCtx.sentinelPress, nodeCtx.sentinelPan}) {
          if (sentinel != nullptr) {
            gestureAPI->removeChildGesture(nodeCtx.group, sentinel);
            gestureAPI->dispose(sentinel);
          }
        }
        gestureAPI->removeGestureFromNode(handler.node, nodeCtx.group);
        gestureAPI->dispose(nodeCtx.group);
      }
      for (auto *recognizer : {nodeCtx.group, nodeCtx.sentinelPress, nodeCtx.sentinelPan}) {
        s_nodeCtxByRecognizer.erase(recognizer);
      }
      if (componentAlive && nodeAPI != nullptr && nodeCtx.touchEventRegistered) {
        nodeAPI->unregisterNodeEvent(handler.node, NODE_TOUCH_EVENT);
        nodeAPI->removeNodeEventReceiver(handler.node, NativeGestureManager::onNodeTouchEvent);
      }
      s_managerByNode.erase(handler.node);
      m_nodes.erase(nodeIt);
    }
  }
  handler.node = nullptr;
}

bool NativeGestureManager::postDelayed(const NativeGestureHandler &handler, uint64_t delayMs,
                                       std::function<void(NativeGestureManager &)> task) {
  auto instanceCAPI = instanceCapiOf(handler);
  if (instanceCAPI == nullptr) {
    return false;
  }
  this->postUntil(instanceCAPI->getTaskExecutor(),
                  std::chrono::steady_clock::now() + std::chrono::milliseconds(delayMs), std::move(task));
  return true;
}

/** RNOH arms its uv timers without uv_update_time, so one created outside a
 * uv_run iteration (an ArkUI callback after the app sat idle) is measured from
 * the loop's stale cached time and fires at once: a tap's maxDurationMs would
 * fail it on the very touch-down. The deadline is kept on steady_clock and an
 * early firing re-posts whatever libuv still owes. */
void NativeGestureManager::postUntil(std::weak_ptr<TaskExecutor> executor,
                                     std::chrono::steady_clock::time_point deadline,
                                     std::function<void(NativeGestureManager &)> task) {
  auto executorNow = executor.lock();
  if (executorNow == nullptr) {
    return;
  }
  const auto remainingMs =
    std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
  executorNow->runDelayedTask(
    TaskThread::MAIN,
    [weakSelf = this->weak_from_this(), executor = std::move(executor), deadline, task = std::move(task)]() mutable {
      auto self = weakSelf.lock();
      if (self == nullptr) {
        return;
      }
      if (std::chrono::steady_clock::now() < deadline) {
        self->postUntil(std::move(executor), deadline, std::move(task));
        return;
      }
      task(*self);
    },
    static_cast<uint64_t>(std::max<int64_t>(1, remainingMs)));
}

NativeGestureHandler *NativeGestureManager::findHandler(int handlerTag) {
  auto it = m_handlersByTag.find(handlerTag);
  return it == m_handlersByTag.end() ? nullptr : it->second.get();
}

// --- Emission ---

/** For the transitions the raw stream drives, with no gesture event in scope. */
folly::dynamic NativeGestureManager::statePayload(const NativeGestureHandler &handler, int state, int oldState) const {
  // an unmeasured frame must not report "outside": BaseButton's onPress
  // requires pointerInside on the ACTIVE events
  const bool frameKnown = handler.width > 0 && handler.height > 0;
  const SlopInsets insets = hitSlopInsets(handler.config);
  const bool pointerInside =
    !frameKnown || insets.contains(handler.lastX, handler.lastY, handler.width, handler.height);
  folly::dynamic payload = folly::dynamic::object("numberOfPointers", std::max(1, handler.pointerCount))(
    "state", state)("pointerInside", pointerInside)("handlerTag", handler.handlerTag)("target", handler.viewTag)(
    "pointerType", handler.pointerType);
  if (oldState != NO_OLD_STATE) {
    payload["oldState"] = oldState;
  }
  payload["x"] = handler.lastX;
  payload["y"] = handler.lastY;
  payload["absoluteX"] = handler.lastAbsX;
  payload["absoluteY"] = handler.lastAbsY;
  switch (handler.type) {
  case GestureType::PAN:
    payload["translationX"] = panTranslationX(handler);
    payload["translationY"] = panTranslationY(handler);
    payload["velocityX"] = handler.velocityX;
    payload["velocityY"] = handler.velocityY;
    break;
  case GestureType::LONG_PRESS:
    payload["duration"] = static_cast<double>(msSince(handler.pressStart));
    break;
  case GestureType::PINCH:
    payload["focalX"] = handler.lastAbsX;
    payload["focalY"] = handler.lastAbsY;
    payload["scale"] = handler.lastValue > 0 ? handler.lastValue : 1;
    payload["velocity"] = handler.lastVelocity;
    break;
  case GestureType::ROTATION:
    payload["anchorX"] = handler.lastAbsX;
    payload["anchorY"] = handler.lastAbsY;
    payload["rotation"] = handler.lastValue;
    payload["velocity"] = handler.lastVelocity;
    break;
  case GestureType::FORCE_TOUCH:
    payload["force"] = handler.lastForce;
    break;
  default:
    break;
  }
  return payload;
}

void NativeGestureManager::emitStateChange(NativeGestureHandler &handler, int state, int oldState) {
  this->emitEvent(handler, "onGestureHandlerStateChange", this->statePayload(handler, state, oldState));
}

void NativeGestureManager::emitUpdate(NativeGestureHandler &handler) {
  this->emitEvent(handler, "onGestureHandlerEvent", this->statePayload(handler, ACTIVE, NO_OLD_STATE));
}

} // namespace rnoh
