/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>

namespace Fenix {

class CallAudioSink {
public:
	virtual ~CallAudioSink() = default;

	virtual void microphone(
		const std::int16_t *samples,
		int frames,
		int channels,
		int rate) = 0;
	virtual void playout(
		const std::int16_t *samples,
		int frames,
		int channels,
		int rate) = 0;

};

class CallAudioTap final {
public:
	void attach(std::shared_ptr<CallAudioSink> sink) {
		const auto lock = std::lock_guard(_mutex);
		_sink = std::move(sink);
	}
	void detach(const std::shared_ptr<CallAudioSink> &sink) {
		const auto lock = std::lock_guard(_mutex);
		if (_sink == sink) {
			_sink = nullptr;
		}
	}

	void microphone(
			const void *samples,
			std::size_t frames,
			std::size_t bytesPerFrame,
			std::size_t channels,
			std::uint32_t rate) {
		if (const auto sink = current(
				samples,
				frames,
				bytesPerFrame,
				channels,
				rate)) {
			sink->microphone(
				static_cast<const std::int16_t*>(samples),
				int(frames),
				int(channels),
				int(rate));
		}
	}
	void playout(
			const void *samples,
			std::size_t frames,
			std::size_t bytesPerFrame,
			std::size_t channels,
			std::uint32_t rate) {
		if (const auto sink = current(
				samples,
				frames,
				bytesPerFrame,
				channels,
				rate)) {
			sink->playout(
				static_cast<const std::int16_t*>(samples),
				int(frames),
				int(channels),
				int(rate));
		}
	}

private:
	[[nodiscard]] std::shared_ptr<CallAudioSink> current(
			const void *samples,
			std::size_t frames,
			std::size_t bytesPerFrame,
			std::size_t channels,
			std::uint32_t rate) const {
		if (!samples
			|| !frames
			|| !rate
			|| channels < 1
			|| channels > 2
			|| bytesPerFrame != channels * sizeof(std::int16_t)) {
			return nullptr;
		}
		const auto lock = std::lock_guard(_mutex);
		return _sink;
	}

	mutable std::mutex _mutex;
	std::shared_ptr<CallAudioSink> _sink;

};

enum class CallVideoSide : unsigned char {
	Outgoing,
	Incoming,
};

struct CallVideoFrame {
	std::shared_ptr<const void> owner;
	const std::uint8_t *y = nullptr;
	const std::uint8_t *u = nullptr;
	const std::uint8_t *v = nullptr;
	int strideY = 0;
	int strideU = 0;
	int strideV = 0;
	int width = 0;
	int height = 0;
};

class CallVideoSink {
public:
	virtual ~CallVideoSink() = default;

	virtual void videoFrame(CallVideoSide side, CallVideoFrame frame) = 0;

};

class CallVideoTap final {
public:
	void attach(std::shared_ptr<CallVideoSink> sink) {
		const auto lock = std::lock_guard(_mutex);
		_sink = std::move(sink);
	}
	void detach(const std::shared_ptr<CallVideoSink> &sink) {
		const auto lock = std::lock_guard(_mutex);
		if (_sink == sink) {
			_sink = nullptr;
		}
	}

	[[nodiscard]] std::shared_ptr<CallVideoSink> sink() const {
		const auto lock = std::lock_guard(_mutex);
		return _sink;
	}

private:
	mutable std::mutex _mutex;
	std::shared_ptr<CallVideoSink> _sink;

};

} // namespace Fenix
