/**
 * MIT License
 *
 * Copyright (C) 2025 Huawei Device Co., Ltd.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "RNGestureHandlerRootViewComponentInstance.h"
#include "RNOH/RNInstanceCAPI.h"

namespace rnoh {

RNGestureHandlerRootViewComponentInstance::RNGestureHandlerRootViewComponentInstance(Context context)
    : CppComponentInstance(std::move(context)) {}

StackNode &RNGestureHandlerRootViewComponentInstance::getLocalRootArkUINode() { return m_stackNode; }

void RNGestureHandlerRootViewComponentInstance::setIsHandlingTouches(bool isHandlingTouches) {
  const bool wasHandlingTouches = m_isHandlingTouches;
  m_isHandlingTouches = isHandlingTouches;
  if (isHandlingTouches && !wasHandlingTouches) {
    this->cancelReactNativeTouches();
  }
}

/** RNOH's lazy cancel keeps cancelled ids in its cached multi-touch event, so RN
 * reports "Cannot find single active touch" after a pinch. CANCEL_TOUCHES drops them now. */
void RNGestureHandlerRootViewComponentInstance::cancelReactNativeTouches() {
  auto rnInstance = m_deps->rnInstance.lock();
  if (rnInstance == nullptr) {
    return;
  }
  auto messageHub = m_deps->arkTSMessageHub;
  if (messageHub == nullptr) {
    return;
  }
  messageHub->handleArkTSMessage({
    .messageName = "CANCEL_TOUCHES",
    .messagePayload = folly::dynamic::object("rnInstanceId", static_cast<int64_t>(rnInstance->getId())),
    .rnInstance = rnInstance,
  });
}

bool RNGestureHandlerRootViewComponentInstance::isHandlingTouches() const { return m_isHandlingTouches; }

/** Upstream RNGestureHandlerRootHelper.requestDisallowInterceptTouchEvent. While
 * RNGH holds the touch there is no RN touch left to take a responder from it. */
void RNGestureHandlerRootViewComponentInstance::onNativeResponderBlockChange(bool isBlocked) {
  if (!isBlocked || m_isHandlingTouches) {
    return;
  }
  auto rnInstance = std::dynamic_pointer_cast<RNInstanceCAPI>(m_deps->rnInstance.lock());
  if (rnInstance == nullptr) {
    return;
  }
  rnInstance->handleArkTSMessage("RNGH::NATIVE_RESPONDER_BLOCKED",
                                 folly::dynamic::object("rootViewTag", this->getTag()));
}

void RNGestureHandlerRootViewComponentInstance::onChildInserted(ComponentInstance::Shared const &childComponentInstance,
                                                                std::size_t index) {
  CppComponentInstance::onChildInserted(childComponentInstance, index);
  m_stackNode.insertChild(childComponentInstance->getLocalRootArkUINode(), index);
}

void RNGestureHandlerRootViewComponentInstance::onChildRemoved(
  ComponentInstance::Shared const &childComponentInstance) {
  CppComponentInstance::onChildRemoved(childComponentInstance);
  m_stackNode.removeChild(childComponentInstance->getLocalRootArkUINode());
}

} // namespace rnoh
