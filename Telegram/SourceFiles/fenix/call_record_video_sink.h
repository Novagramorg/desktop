/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

#include "fenix/call_record_tap.h"

namespace rtc {
template <typename VideoFrameT>
class VideoSinkInterface;
} // namespace rtc

namespace webrtc {
class VideoFrame;
} // namespace webrtc

namespace Fenix {

using CallVideoSinkInterface = rtc::VideoSinkInterface<webrtc::VideoFrame>;

// Built in td_ui: only that target sees WebRTC's headers.
[[nodiscard]] std::shared_ptr<CallVideoSinkInterface> WrapCallVideoSink(
	const std::shared_ptr<CallVideoSinkInterface> &original,
	std::shared_ptr<CallVideoTap> tap,
	CallVideoSide side);

} // namespace Fenix
