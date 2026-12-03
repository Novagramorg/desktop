/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/call_record_video_sink.h"

#include <api/video/i420_buffer.h>
#include <api/video/video_frame.h>
#include <api/video/video_frame_buffer.h>
#include <api/video/video_sink_interface.h>

namespace Fenix {
namespace {

constexpr auto kMaxSide = 4096;

class RecordVideoSink final : public CallVideoSinkInterface {
public:
	RecordVideoSink(
		std::weak_ptr<CallVideoSinkInterface> original,
		std::shared_ptr<CallVideoTap> tap,
		CallVideoSide side);

	void OnFrame(const webrtc::VideoFrame &frame) override;
	void OnDiscardedFrame() override;
	void OnConstraintsChanged(
		const webrtc::VideoTrackSourceConstraints &constraints) override;

private:
	void record(const webrtc::VideoFrame &frame) const;

	const std::weak_ptr<CallVideoSinkInterface> _original;
	const std::shared_ptr<CallVideoTap> _tap;
	const CallVideoSide _side;

};

RecordVideoSink::RecordVideoSink(
	std::weak_ptr<CallVideoSinkInterface> original,
	std::shared_ptr<CallVideoTap> tap,
	CallVideoSide side)
: _original(std::move(original))
, _tap(std::move(tap))
, _side(side) {
}

void RecordVideoSink::OnFrame(const webrtc::VideoFrame &frame) {
	if (const auto original = _original.lock()) {
		original->OnFrame(frame);
	}
	record(frame);
}

void RecordVideoSink::OnDiscardedFrame() {
	if (const auto original = _original.lock()) {
		original->OnDiscardedFrame();
	}
}

void RecordVideoSink::OnConstraintsChanged(
		const webrtc::VideoTrackSourceConstraints &constraints) {
	if (const auto original = _original.lock()) {
		original->OnConstraintsChanged(constraints);
	}
}

void RecordVideoSink::record(const webrtc::VideoFrame &frame) const {
	const auto sink = _tap->sink();
	if (!sink) {
		return;
	}
	const auto buffer = frame.video_frame_buffer();
	if (!buffer) {
		return;
	}
	auto i420 = webrtc::scoped_refptr<webrtc::I420BufferInterface>(
		buffer->ToI420());
	if (!i420) {
		return;
	} else if (frame.rotation() != webrtc::kVideoRotation_0) {
		i420 = webrtc::I420Buffer::Rotate(*i420, frame.rotation());
		if (!i420) {
			return;
		}
	}
	const auto width = i420->width();
	const auto height = i420->height();
	if (width <= 0
		|| height <= 0
		|| width > kMaxSide
		|| height > kMaxSide
		|| !i420->DataY()
		|| !i420->DataU()
		|| !i420->DataV()) {
		return;
	}
	auto result = CallVideoFrame{
		.y = i420->DataY(),
		.u = i420->DataU(),
		.v = i420->DataV(),
		.strideY = i420->StrideY(),
		.strideU = i420->StrideU(),
		.strideV = i420->StrideV(),
		.width = width,
		.height = height,
	};
	result.owner = std::make_shared<
		webrtc::scoped_refptr<webrtc::I420BufferInterface>>(std::move(i420));
	sink->videoFrame(_side, std::move(result));
}

} // namespace

std::shared_ptr<CallVideoSinkInterface> WrapCallVideoSink(
		const std::shared_ptr<CallVideoSinkInterface> &original,
		std::shared_ptr<CallVideoTap> tap,
		CallVideoSide side) {
	if (!tap) {
		return original;
	}
	return std::make_shared<RecordVideoSink>(original, std::move(tap), side);
}

} // namespace Fenix
