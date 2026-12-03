/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/call_recorder.h"

#include "base/concurrent_timer.h"
#include "fenix/call_record_tap.h"
#include "ffmpeg/ffmpeg_utility.h"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <vector>

namespace Fenix {
namespace {

constexpr auto kRate = 48000;
constexpr auto kBitRate = 64000;
constexpr auto kTick = crl::time(10);
constexpr auto kPrime = crl::time(120);
constexpr auto kRingFrames = std::int64_t(kRate) * 2;
constexpr auto kLeadHigh = kRate * 400 / 1000;
constexpr auto kLeadLow = kRate * 150 / 1000;
constexpr auto kMaxCatchUp = std::int64_t(kRate);
constexpr auto kMinFrames = std::int64_t(kRate) / 2;
constexpr auto kAacFrame = 1024;
constexpr auto kAacLowComplexity = 2;
constexpr auto kRateIndex = 3;
constexpr auto kChannels = 1;
constexpr auto kAdtsHeader = 7;
constexpr auto kAdtsMaxLength = (1 << 13) - 1;
constexpr auto kFlushEach = 50;
constexpr auto kLastVideoFrame = crl::time(100);
constexpr auto kVideoTimeBase = AVRational{ 1, 1000 };
constexpr auto kAdtsRates = std::array<int, 13>{
	96000,
	88200,
	64000,
	48000,
	44100,
	32000,
	24000,
	22050,
	16000,
	12000,
	11025,
	8000,
	7350,
};

[[nodiscard]] std::int16_t ToSample(float value) {
	return std::int16_t(std::clamp(int(value), -32768, 32767));
}

class Ring final {
public:
	Ring() : _data(std::size_t(kRingFrames)) {
	}

	void push(const std::int16_t *values, int count) {
		const auto head = _head.load(std::memory_order_relaxed);
		const auto tail = _tail.load(std::memory_order_acquire);
		count = int(std::min(std::int64_t(count), kRingFrames - (head - tail)));
		for (auto i = 0; i != count; ++i) {
			_data[(head + i) % kRingFrames] = values[i];
		}
		_head.store(head + count, std::memory_order_release);
	}

	[[nodiscard]] int available() const {
		return int(_head.load(std::memory_order_acquire)
			- _tail.load(std::memory_order_relaxed));
	}

	int pop(std::int16_t *to, int count) {
		const auto tail = _tail.load(std::memory_order_relaxed);
		const auto head = _head.load(std::memory_order_acquire);
		const auto take = int(std::min(std::int64_t(count), head - tail));
		for (auto i = 0; i != take; ++i) {
			to[i] = _data[(tail + i) % kRingFrames];
		}
		_tail.store(tail + take, std::memory_order_release);
		return take;
	}

	void drop(int count) {
		const auto tail = _tail.load(std::memory_order_relaxed);
		const auto head = _head.load(std::memory_order_acquire);
		const auto take = std::min(std::int64_t(count), head - tail);
		_tail.store(tail + take, std::memory_order_release);
	}

private:
	std::vector<std::int16_t> _data;
	std::atomic<std::int64_t> _head = 0;
	std::atomic<std::int64_t> _tail = 0;

};

class ToMono final {
public:
	void feed(
		const std::int16_t *samples,
		int frames,
		int channels,
		int rate,
		Ring &to);

private:
	[[nodiscard]] float mono(
		const std::int16_t *samples,
		int frame,
		int channels) const;

	std::vector<std::int16_t> _out;
	int _rate = 0;
	float _last = 0.f;
	bool _hasLast = false;
	double _position = 0.;

};

float ToMono::mono(
		const std::int16_t *samples,
		int frame,
		int channels) const {
	if (!samples) {
		return 0.f;
	}
	auto sum = 0;
	for (auto channel = 0; channel != channels; ++channel) {
		sum += samples[frame * channels + channel];
	}
	return float(sum) / channels;
}

void ToMono::feed(
		const std::int16_t *samples,
		int frames,
		int channels,
		int rate,
		Ring &to) {
	if (frames <= 0 || channels <= 0 || rate <= 0) {
		return;
	}
	if (_rate != rate) {
		_rate = rate;
		_hasLast = false;
		_position = 0.;
	}
	_out.clear();
	if (rate == kRate) {
		for (auto frame = 0; frame != frames; ++frame) {
			_out.push_back(ToSample(mono(samples, frame, channels)));
		}
	} else {
		const auto step = double(rate) / kRate;
		for (auto frame = 0; frame != frames; ++frame) {
			const auto next = mono(samples, frame, channels);
			if (!_hasLast) {
				_last = next;
				_hasLast = true;
				_out.push_back(ToSample(next));
				_position = step;
				continue;
			}
			while (_position < 1.) {
				const auto value = _last + (next - _last) * float(_position);
				_out.push_back(ToSample(value));
				_position += step;
			}
			_position -= 1.;
			_last = next;
		}
	}
	to.push(_out.data(), int(_out.size()));
}

struct AdtsFrame {
	int profile = 0;
	int rateIndex = 0;
	int channels = 0;
	QByteArray payload;
};

[[nodiscard]] bool ReadAdtsFrame(QFile &file, AdtsFrame &frame) {
	auto header = std::array<uchar, 9>();
	const auto bytes = reinterpret_cast<char*>(header.data());
	if (file.read(bytes, kAdtsHeader) != kAdtsHeader
		|| header[0] != 0xFF
		|| (header[1] & 0xF6) != 0xF0) {
		return false;
	}
	const auto headerSize = (header[1] & 0x01) ? 7 : 9;
	const auto extra = headerSize - kAdtsHeader;
	if (extra > 0 && file.read(bytes + kAdtsHeader, extra) != extra) {
		return false;
	}
	const auto length = ((header[3] & 0x03) << 11)
		| (header[4] << 3)
		| (header[5] >> 5);
	if (length <= headerSize) {
		return false;
	}
	frame.profile = (header[2] >> 6) & 0x03;
	frame.rateIndex = (header[2] >> 2) & 0x0F;
	frame.channels = ((header[2] & 0x01) << 2) | ((header[3] >> 6) & 0x03);
	frame.payload = file.read(length - headerSize);
	return (frame.payload.size() == length - headerSize);
}

struct FileWriteWrap {
	QFile *file = nullptr;

#if DA_FFMPEG_CONST_WRITE_CALLBACK
	static int Write(void *opaque, const uint8_t *buffer, int size) {
#else
	static int Write(void *opaque, uint8_t *buffer, int size) {
#endif
		const auto file = static_cast<FileWriteWrap*>(opaque)->file;
		const auto written = file->write(
			reinterpret_cast<const char*>(buffer),
			size);
		return (written == size) ? size : AVERROR(EIO);
	}

	static int64_t Seek(void *opaque, int64_t offset, int whence) {
		const auto file = static_cast<FileWriteWrap*>(opaque)->file;
		const auto to = [&](int64_t position) -> int64_t {
			return (position >= 0 && file->seek(position)) ? position : -1;
		};
		switch (whence) {
		case SEEK_SET: return to(offset);
		case SEEK_CUR: return to(file->pos() + offset);
		case SEEK_END: return to(file->size() + offset);
		case AVSEEK_SIZE: return file->size();
		default: return -1;
		}
	}
};

[[nodiscard]] bool ValidAdts(const AdtsFrame &frame) {
	return (frame.rateIndex < int(kAdtsRates.size()))
		&& (frame.channels >= 1)
		&& (frame.channels <= 2);
}

[[nodiscard]] bool SameAdts(const AdtsFrame &a, const AdtsFrame &b) {
	return (a.profile == b.profile)
		&& (a.rateIndex == b.rateIndex)
		&& (a.channels == b.channels);
}

[[nodiscard]] AVStream *AddAacStream(
		not_null<AVFormatContext*> format,
		const AdtsFrame &frame) {
	const auto out = avformat_new_stream(format, nullptr);
	if (!out) {
		FFmpeg::LogError("avformat_new_stream", "AAC");
		return nullptr;
	}
	const auto rate = kAdtsRates[frame.rateIndex];
	const auto parameters = out->codecpar;
	parameters->codec_type = AVMEDIA_TYPE_AUDIO;
	parameters->codec_id = AV_CODEC_ID_AAC;
	parameters->sample_rate = rate;
	parameters->frame_size = kAacFrame;
	av_channel_layout_default(&parameters->ch_layout, frame.channels);
	parameters->extradata = static_cast<uint8_t*>(
		av_mallocz(2 + AV_INPUT_BUFFER_PADDING_SIZE));
	if (!parameters->extradata) {
		return nullptr;
	}
	parameters->extradata_size = 2;
	const auto config = ((frame.profile + 1) << 11)
		| (frame.rateIndex << 7)
		| (frame.channels << 3);
	parameters->extradata[0] = uint8_t(config >> 8);
	parameters->extradata[1] = uint8_t(config & 0xFF);
	out->time_base = AVRational{ 1, rate };
	return out;
}

[[nodiscard]] AVStream *AddH264Stream(
		not_null<AVFormatContext*> format,
		const CallVideoStream &video) {
	const auto out = avformat_new_stream(format, nullptr);
	if (!out) {
		FFmpeg::LogError("avformat_new_stream", "H264");
		return nullptr;
	}
	const auto &extradata = video.extradata();
	const auto parameters = out->codecpar;
	parameters->codec_type = AVMEDIA_TYPE_VIDEO;
	parameters->codec_id = AV_CODEC_ID_H264;
	parameters->format = AV_PIX_FMT_YUV420P;
	parameters->width = video.size().width();
	parameters->height = video.size().height();
	parameters->color_range = AVCOL_RANGE_MPEG;
	parameters->color_primaries = AVCOL_PRI_SMPTE170M;
	parameters->color_trc = AVCOL_TRC_SMPTE170M;
	parameters->color_space = AVCOL_SPC_SMPTE170M;
	parameters->extradata = static_cast<uint8_t*>(av_mallocz(
		extradata.size() + AV_INPUT_BUFFER_PADDING_SIZE));
	if (!parameters->extradata) {
		return nullptr;
	}
	parameters->extradata_size = extradata.size();
	memcpy(parameters->extradata, extradata.constData(), extradata.size());
	out->time_base = kVideoTimeBase;
	return out;
}

[[nodiscard]] bool WritePacket(
		not_null<AVFormatContext*> format,
		not_null<AVPacket*> packet,
		not_null<AVStream*> out,
		const QByteArray &data,
		std::int64_t pts,
		std::int64_t duration,
		AVRational timeBase,
		bool key) {
	const auto size = int(data.size());
	auto error = FFmpeg::AvErrorWrap(av_new_packet(packet, size));
	if (error) {
		FFmpeg::LogError("av_new_packet", error);
		return false;
	}
	memcpy(packet->data, data.constData(), size);
	packet->pts = packet->dts = pts;
	packet->duration = duration;
	packet->flags = key ? AV_PKT_FLAG_KEY : 0;
	packet->stream_index = out->index;
	av_packet_rescale_ts(packet, timeBase, out->time_base);
	error = FFmpeg::AvErrorWrap(av_interleaved_write_frame(format, packet));
	if (error) {
		av_packet_unref(packet);
		FFmpeg::LogError("av_interleaved_write_frame", error);
		return false;
	}
	return true;
}

[[nodiscard]] crl::time Mux(
		const QString &streamPath,
		const QString &targetPath,
		CallVideoStream *video,
		CallVideoPacket next) {
	auto stream = QFile(streamPath);
	if (!stream.open(QIODevice::ReadOnly)) {
		return 0;
	}
	auto frame = AdtsFrame();
	if (!ReadAdtsFrame(stream, frame) || !ValidAdts(frame)) {
		return CallRecorder::kNoAudio;
	}
	const auto first = frame;
	const auto rate = kAdtsRates[first.rateIndex];

	const auto temporary = targetPath + u".part"_q;
	auto target = QFile(temporary);
	if (!target.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return 0;
	}
	const auto fail = [&] {
		target.close();
		QFile::remove(temporary);
		return crl::time(0);
	};
	auto wrap = FileWriteWrap{ .file = &target };
	auto format = FFmpeg::MakeWriteFormatPointer(
		static_cast<void*>(&wrap),
		nullptr,
		&FileWriteWrap::Write,
		&FileWriteWrap::Seek,
		"mp4"_q);
	if (!format) {
		return fail();
	}
	const auto audio = AddAacStream(format.get(), first);
	const auto picture = video
		? AddH264Stream(format.get(), *video)
		: nullptr;
	if (!audio || (video && !picture)) {
		return fail();
	}
	auto error = FFmpeg::AvErrorWrap(avformat_write_header(
		format.get(),
		nullptr));
	if (error) {
		FFmpeg::LogError("avformat_write_header", error);
		return fail();
	}
	auto packet = av_packet_alloc();
	if (!packet) {
		return fail();
	}
	const auto guard = gsl::finally([&] {
		av_packet_free(&packet);
	});
	auto count = std::int64_t(0);
	auto hasAudio = true;
	auto hasVideo = (picture != nullptr);
	while (hasAudio || hasVideo) {
		const auto audioFirst = hasAudio
			&& (!hasVideo
				|| (count * kAacFrame * 1000 <= next.pts * rate));
		if (audioFirst) {
			if (!WritePacket(
					format.get(),
					packet,
					audio,
					frame.payload,
					count * kAacFrame,
					kAacFrame,
					AVRational{ 1, rate },
					true)) {
				return fail();
			}
			++count;
			hasAudio = ReadAdtsFrame(stream, frame) && SameAdts(frame, first);
			continue;
		}
		auto following = CallVideoPacket();
		const auto more = video->read(following);
		if (more && following.pts <= next.pts) {
			following.pts = next.pts + 1;
		}
		if (!WritePacket(
				format.get(),
				packet,
				picture,
				next.data,
				next.pts,
				more ? (following.pts - next.pts) : kLastVideoFrame,
				kVideoTimeBase,
				next.key)) {
			return fail();
		}
		next = std::move(following);
		hasVideo = more;
	}

	error = FFmpeg::AvErrorWrap(av_write_trailer(format.get()));
	if (error) {
		FFmpeg::LogError("av_write_trailer", error);
		return fail();
	}
	format = nullptr;
	if (!target.flush() || target.error() != QFileDevice::NoError) {
		return fail();
	}
	target.close();
	if (!QFile::rename(temporary, targetPath)) {
		QFile::remove(temporary);
		return 0;
	}
	return crl::time(count * kAacFrame * 1000 / rate);
}

} // namespace

class CallRecorder::Mixer final : public CallAudioSink {
public:
	void microphone(
			const std::int16_t *samples,
			int frames,
			int channels,
			int rate) override {
		if (_stopped.load(std::memory_order_acquire)) {
			return;
		}
		const auto muted = _muted.load(std::memory_order_relaxed);
		_microphone.feed(
			muted ? nullptr : samples,
			frames,
			channels,
			rate,
			_near);
	}
	void playout(
			const std::int16_t *samples,
			int frames,
			int channels,
			int rate) override {
		if (_stopped.load(std::memory_order_acquire)) {
			return;
		}
		_playout.feed(samples, frames, channels, rate, _far);
	}

	void setMuted(bool muted) {
		_muted.store(muted, std::memory_order_relaxed);
	}
	void stop() {
		_stopped.store(true, std::memory_order_release);
	}

	[[nodiscard]] bool hasSound() const {
		return (_near.available() > 0) || (_far.available() > 0);
	}
	[[nodiscard]] int buffered() const {
		return std::max(_near.available(), _far.available());
	}

	void mix(float *to, int count) {
		_nearSamples.resize(count);
		_farSamples.resize(count);
		const auto nearCount = _near.pop(_nearSamples.data(), count);
		const auto farCount = _far.pop(_farSamples.data(), count);
		std::fill(_nearSamples.begin() + nearCount, _nearSamples.end(), 0);
		std::fill(_farSamples.begin() + farCount, _farSamples.end(), 0);
		for (auto i = 0; i != count; ++i) {
			const auto sum = int(_nearSamples[i]) + int(_farSamples[i]);
			to[i] = std::clamp(sum, -32768, 32767) / 32768.f;
		}
	}

	void trim() {
		for (const auto ring : { &_near, &_far }) {
			const auto available = ring->available();
			if (available > kLeadHigh) {
				ring->drop(available - kLeadLow);
			}
		}
	}

private:
	Ring _near;
	Ring _far;
	ToMono _microphone;
	ToMono _playout;
	std::vector<std::int16_t> _nearSamples;
	std::vector<std::int16_t> _farSamples;
	std::atomic<bool> _muted = false;
	std::atomic<bool> _stopped = false;

};

class CallRecorder::Encoder final {
public:
	Encoder(
		crl::weak_on_queue<Encoder> weak,
		std::shared_ptr<Mixer> mixer,
		QString streamPath,
		QString targetPath,
		Fn<void()> broken,
		Fn<void(QString, crl::time)> saved,
		std::shared_ptr<CallVideoRecorder> video,
		QString videoStreamPath,
		QString videoTargetPath);

	void stop(Fn<void(CallRecorderResult)> done);

private:
	[[nodiscard]] bool open();
	void tick();
	void produce(std::int64_t frames);
	void sendFrame();
	void receivePackets();
	[[nodiscard]] bool writeAdts(const uint8_t *data, int size);
	void fail();
	[[nodiscard]] CallRecorderResult finish();

	const std::shared_ptr<Mixer> _mixer;
	const QString _streamPath;
	const QString _targetPath;
	const Fn<void()> _broken;
	const Fn<void(QString, crl::time)> _saved;
	const std::shared_ptr<CallVideoRecorder> _video;
	const QString _videoStreamPath;
	const QString _videoTargetPath;
	QFile _file;
	FFmpeg::CodecPointer _codec;
	FFmpeg::FramePointer _frame;
	int _filled = 0;
	std::int64_t _produced = 0;
	std::int64_t _encoded = 0;
	crl::time _startedAt = 0;
	int _unflushed = 0;
	bool _failed = false;
	base::ConcurrentTimer _timer;

};

CallRecorder::Encoder::Encoder(
	crl::weak_on_queue<Encoder> weak,
	std::shared_ptr<Mixer> mixer,
	QString streamPath,
	QString targetPath,
	Fn<void()> broken,
	Fn<void(QString, crl::time)> saved,
	std::shared_ptr<CallVideoRecorder> video,
	QString videoStreamPath,
	QString videoTargetPath)
: _mixer(std::move(mixer))
, _streamPath(std::move(streamPath))
, _targetPath(std::move(targetPath))
, _broken(std::move(broken))
, _saved(std::move(saved))
, _video(std::move(video))
, _videoStreamPath(std::move(videoStreamPath))
, _videoTargetPath(std::move(videoTargetPath))
, _timer(weak, [=] { tick(); }) {
	if (open()) {
		_timer.callOnce(kTick);
	} else {
		fail();
	}
}

bool CallRecorder::Encoder::open() {
	const auto codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
	if (!codec) {
		FFmpeg::LogError("avcodec_find_encoder", "AAC");
		return false;
	}
	_codec = FFmpeg::CodecPointer(avcodec_alloc_context3(codec));
	if (!_codec) {
		FFmpeg::LogError("avcodec_alloc_context3", "AAC");
		return false;
	}
	_codec->sample_fmt = AV_SAMPLE_FMT_FLTP;
	_codec->bit_rate = kBitRate;
	_codec->sample_rate = kRate;
	_codec->ch_layout = AV_CHANNEL_LAYOUT_MONO;
	_codec->time_base = AVRational{ 1, kRate };

	auto error = FFmpeg::AvErrorWrap(avcodec_open2(
		_codec.get(),
		codec,
		nullptr));
	if (error) {
		FFmpeg::LogError("avcodec_open2", error, "AAC");
		return false;
	} else if (_codec->frame_size <= 0) {
		FFmpeg::LogError("avcodec_open2", "AAC frame size");
		return false;
	}

	_frame = FFmpeg::MakeFramePointer();
	if (!_frame) {
		return false;
	}
	_frame->nb_samples = _codec->frame_size;
	_frame->format = _codec->sample_fmt;
	_frame->sample_rate = _codec->sample_rate;
	av_channel_layout_copy(&_frame->ch_layout, &_codec->ch_layout);
	error = FFmpeg::AvErrorWrap(av_frame_get_buffer(_frame.get(), 0));
	if (error) {
		FFmpeg::LogError("av_frame_get_buffer", error, "AAC");
		return false;
	}

	_file.setFileName(_streamPath);
	return _file.open(QIODevice::WriteOnly | QIODevice::Truncate);
}

void CallRecorder::Encoder::tick() {
	if (_failed) {
		return;
	}
	// ConcurrentTimer::callEach fires only once, so re-arm on every tick.
	_timer.callOnce(kTick);
	const auto now = crl::now();
	if (!_startedAt) {
		if (!_mixer->hasSound()) {
			return;
		}
		_startedAt = now;
		if (_video) {
			_video->setTimeline(now);
		}
	}
	// WHY: the two sides arrive on their own threads with some jitter, so
	// the file runs a little behind real time and a late buffer still lands
	// in its place instead of becoming a gap.
	const auto behind = std::max(now - _startedAt - kPrime, crl::time(0));
	const auto due = std::int64_t(behind) * kRate / 1000;
	produce(std::min(due - _produced, kMaxCatchUp));
	_mixer->trim();
}

void CallRecorder::Encoder::produce(std::int64_t frames) {
	const auto size = _codec->frame_size;
	while (frames > 0 && !_failed) {
		if (!_filled && av_frame_make_writable(_frame.get()) < 0) {
			FFmpeg::LogError("av_frame_make_writable", "AAC");
			fail();
			return;
		}
		const auto count = int(std::min(frames, std::int64_t(size - _filled)));
		const auto samples = reinterpret_cast<float*>(_frame->data[0]);
		_mixer->mix(samples + _filled, count);
		_filled += count;
		_produced += count;
		frames -= count;
		if (_filled == size) {
			sendFrame();
		}
	}
}

void CallRecorder::Encoder::sendFrame() {
	_frame->nb_samples = _filled;
	_frame->pts = _encoded;
	_encoded += _filled;
	_filled = 0;
	const auto error = FFmpeg::AvErrorWrap(avcodec_send_frame(
		_codec.get(),
		_frame.get()));
	if (error) {
		FFmpeg::LogError("avcodec_send_frame", error, "AAC");
		fail();
		return;
	}
	receivePackets();
}

void CallRecorder::Encoder::receivePackets() {
	auto packet = av_packet_alloc();
	if (!packet) {
		fail();
		return;
	}
	const auto guard = gsl::finally([&] {
		av_packet_free(&packet);
	});
	while (!_failed) {
		const auto error = FFmpeg::AvErrorWrap(avcodec_receive_packet(
			_codec.get(),
			packet));
		if (error.code() == AVERROR(EAGAIN)
			|| error.code() == AVERROR_EOF) {
			return;
		} else if (error) {
			FFmpeg::LogError("avcodec_receive_packet", error, "AAC");
			fail();
			return;
		}
		const auto written = writeAdts(packet->data, packet->size);
		av_packet_unref(packet);
		if (!written) {
			fail();
		}
	}
}

bool CallRecorder::Encoder::writeAdts(const uint8_t *data, int size) {
	if (size <= 0) {
		return true;
	}
	const auto length = size + kAdtsHeader;
	if (length > kAdtsMaxLength) {
		return false;
	}
	const char header[kAdtsHeader] = {
		char(0xFF),
		char(0xF1),
		char(((kAacLowComplexity - 1) << 6)
			| (kRateIndex << 2)
			| (kChannels >> 2)),
		char(((kChannels & 3) << 6) | (length >> 11)),
		char((length & 0x7FF) >> 3),
		char(((length & 7) << 5) | 0x1F),
		char(0xFC),
	};
	if (_file.write(header, kAdtsHeader) != kAdtsHeader
		|| _file.write(reinterpret_cast<const char*>(data), size) != size) {
		return false;
	} else if (++_unflushed >= kFlushEach) {
		_unflushed = 0;
		return _file.flush();
	}
	return true;
}

void CallRecorder::Encoder::fail() {
	if (_failed) {
		return;
	}
	_failed = true;
	_timer.cancel();
	if (const auto broken = _broken) {
		crl::on_main([=] {
			broken();
		});
	}
}

void CallRecorder::Encoder::stop(Fn<void(CallRecorderResult)> done) {
	_timer.cancel();
	const auto result = finish();
	crl::on_main([=] {
		done(result);
	});
}

CallRecorderResult CallRecorder::Encoder::finish() {
	using Type = CallRecorderResult::Type;

	if (!_failed && _startedAt) {
		const auto behind = std::max(
			crl::now() - _startedAt - kPrime,
			crl::time(0));
		const auto due = std::int64_t(behind) * kRate / 1000;
		produce(std::max(
			std::min(due - _produced, kMaxCatchUp),
			std::int64_t(_mixer->buffered())));
	}
	if (!_failed && _codec) {
		if (_filled > 0) {
			sendFrame();
		}
		if (!_failed) {
			const auto error = FFmpeg::AvErrorWrap(avcodec_send_frame(
				_codec.get(),
				nullptr));
			if (error) {
				FFmpeg::LogError("avcodec_send_frame", error, "AAC");
				fail();
			} else {
				receivePackets();
			}
		}
	}
	if (_file.isOpen()) {
		if (!_file.flush()) {
			fail();
		}
		_file.close();
	}
	const auto withVideo = _video && _video->finish();
	const auto size = QFileInfo(_streamPath).size();
	if (size <= 0 || _produced < kMinFrames) {
		QFile::remove(_streamPath);
		if (_video) {
			QFile::remove(_videoStreamPath);
		}
		return { .type = (_failed ? Type::Failed : Type::Nothing) };
	}
	auto path = _videoTargetPath;
	auto duration = withVideo
		? CallRecorder::FinishWithVideo(
			_streamPath,
			_videoStreamPath,
			_videoTargetPath)
		: CallRecorder::kNoVideo;
	if (duration <= 0 && duration != CallRecorder::kNoAudio) {
		path = _targetPath;
		duration = CallRecorder::Finish(_streamPath, _targetPath);
	}
	if (duration <= 0) {
		return { .type = Type::Failed };
	}
	if (_saved) {
		_saved(path, duration);
	}
	if (_video) {
		QFile::remove(_videoStreamPath);
	}
	QFile::remove(_streamPath);
	return { .type = Type::Saved, .duration = duration, .path = path };
}

CallRecorder::CallRecorder(
	const QString &streamPath,
	const QString &targetPath,
	Fn<void()> broken,
	Fn<void(QString path, crl::time duration)> savedOnQueue,
	std::optional<CallRecorderVideo> video)
: _mixer(std::make_shared<Mixer>())
, _video(video
	? std::make_shared<CallVideoRecorder>(video->streamPath, video->quality)
	: nullptr)
, _encoder(
	_mixer,
	streamPath,
	targetPath,
	std::move(broken),
	std::move(savedOnQueue),
	_video,
	video ? video->streamPath : QString(),
	video ? video->targetPath : QString()) {
}

CallRecorder::~CallRecorder() = default;

std::shared_ptr<CallAudioSink> CallRecorder::sink() const {
	return _mixer;
}

std::shared_ptr<CallVideoSink> CallRecorder::videoSink() const {
	return _video ? _video->sink() : nullptr;
}

void CallRecorder::setMuted(bool muted) {
	_mixer->setMuted(muted);
}

void CallRecorder::setVideoLayout(CallVideoLayout layout) {
	if (_video) {
		_video->setLayout(layout);
	}
}

void CallRecorder::stop(Fn<void(CallRecorderResult)> done) {
	_mixer->stop();
	if (_video) {
		_video->stop();
	}
	_encoder.with([done = std::move(done)](Encoder &encoder) mutable {
		encoder.stop(std::move(done));
	});
}

crl::time CallRecorder::Finish(
		const QString &streamPath,
		const QString &targetPath) {
	return Mux(streamPath, targetPath, nullptr, {});
}

crl::time CallRecorder::FinishWithVideo(
		const QString &streamPath,
		const QString &videoPath,
		const QString &targetPath) {
	auto video = CallVideoStream(videoPath);
	auto first = CallVideoPacket();
	if (!video.valid() || !video.read(first) || !first.key) {
		return kNoVideo;
	}
	return Mux(streamPath, targetPath, &video, std::move(first));
}

} // namespace Fenix
