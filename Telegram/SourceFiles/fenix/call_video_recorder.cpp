/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/call_video_recorder.h"

#include "base/concurrent_timer.h"
#include "fenix/call_record_tap.h"
#include "ffmpeg/ffmpeg_utility.h"

#include <QtCore/QtEndian>

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

namespace Fenix {
namespace {

constexpr auto kMagic = std::array<char, 4>{ 'N', 'G', 'V', '1' };
constexpr auto kHeaderSize = 16;
constexpr auto kRecordSize = 16;
constexpr auto kMaxSide = 4096;
constexpr auto kMaxExtradata = 4096;
constexpr auto kMaxPacket = 64 * 1024 * 1024;
constexpr auto kRepeatEach = crl::time(1000);
constexpr auto kFlushEach = 30;
constexpr auto kKeyFlag = 0x01;
constexpr auto kBlackY = 16;
constexpr auto kBlackUV = 128;
constexpr auto kTimeBase = AVRational{ 1, 1000 };

[[nodiscard]] int Index(CallVideoSide side) {
	return (side == CallVideoSide::Outgoing) ? 0 : 1;
}

[[nodiscard]] int Even(int value) {
	return value & ~1;
}

[[nodiscard]] QSize FitSize(QSize frame, QSize box) {
	const auto width = std::max(Even(box.width()), 2);
	const auto height = std::max(Even(box.height()), 2);
	const auto scale = std::min(
		width / double(frame.width()),
		height / double(frame.height()));
	const auto side = [&](int value, int limit) {
		return std::clamp(Even(int(std::lround(value * scale))), 2, limit);
	};
	return QSize(side(frame.width(), width), side(frame.height(), height));
}

[[nodiscard]] int RoundedInset(int row, int height, double radius) {
	if (radius <= 0.) {
		return 0;
	}
	const auto distance = (row < radius)
		? (radius - row - 0.5)
		: (row >= height - radius)
		? (row - (height - radius) + 0.5)
		: 0.;
	if (distance <= 0.) {
		return 0;
	}
	const auto dy = std::min(distance, radius);
	return int(std::ceil(radius - std::sqrt(radius * radius - dy * dy)));
}

void FillBlack(not_null<AVFrame*> frame) {
	const auto height = frame->height;
	const auto chroma = (height + 1) / 2;
	for (auto row = 0; row != height; ++row) {
		memset(
			frame->data[0] + row * frame->linesize[0],
			kBlackY,
			frame->width);
	}
	for (auto plane = 1; plane != 3; ++plane) {
		for (auto row = 0; row != chroma; ++row) {
			memset(
				frame->data[plane] + row * frame->linesize[plane],
				kBlackUV,
				(frame->width + 1) / 2);
		}
	}
}

void Blit(
		not_null<const AVFrame*> from,
		not_null<AVFrame*> to,
		QRect rect,
		bool mirror,
		int radius) {
	for (auto plane = 0; plane != 3; ++plane) {
		const auto shift = plane ? 1 : 0;
		const auto width = rect.width() >> shift;
		const auto height = rect.height() >> shift;
		const auto x = rect.x() >> shift;
		const auto y = rect.y() >> shift;
		const auto planeRadius = double(radius >> shift);
		for (auto row = 0; row != height; ++row) {
			const auto inset = std::min(
				RoundedInset(row, height, planeRadius),
				width / 2);
			const auto source = from->data[plane]
				+ row * from->linesize[plane];
			const auto target = to->data[plane]
				+ (y + row) * to->linesize[plane]
				+ x;
			if (!mirror) {
				memcpy(
					target + inset,
					source + inset,
					width - 2 * inset);
			} else {
				for (auto i = inset; i < width - inset; ++i) {
					target[i] = source[width - 1 - i];
				}
			}
		}
	}
}

void Append32(QByteArray &to, std::int32_t value) {
	const auto le = qToLittleEndian(value);
	to.append(reinterpret_cast<const char*>(&le), sizeof(le));
}

void Append64(QByteArray &to, std::int64_t value) {
	const auto le = qToLittleEndian(value);
	to.append(reinterpret_cast<const char*>(&le), sizeof(le));
}

[[nodiscard]] std::int32_t Read32(const char *data) {
	return qFromLittleEndian<std::int32_t>(data);
}

[[nodiscard]] std::int64_t Read64(const char *data) {
	return qFromLittleEndian<std::int64_t>(data);
}

} // namespace

class CallVideoRecorder::Frames final : public CallVideoSink {
public:
	struct Slot {
		CallVideoFrame frame;
		crl::time arrived = 0;
		std::uint64_t serial = 0;
	};
	struct Snapshot {
		std::array<Slot, 2> slots;
		CallVideoLayout layout;
		bool stopped = false;
	};

	void videoFrame(CallVideoSide side, CallVideoFrame frame) override;

	[[nodiscard]] Snapshot snapshot() const;
	void setLayout(CallVideoLayout layout);
	void setTimeline(crl::time start);
	[[nodiscard]] crl::time timeline() const;
	void stop();

private:
	[[nodiscard]] bool shows(CallVideoSide side) const;

	mutable std::mutex _mutex;
	std::array<Slot, 2> _slots;
	CallVideoLayout _layout;
	std::uint64_t _serial = 0;
	bool _stopped = false;
	std::atomic<crl::time> _timeline = 0;

};

bool CallVideoRecorder::Frames::shows(CallVideoSide side) const {
	return (side == CallVideoSide::Outgoing)
		? _layout.outgoing
		: _layout.incoming;
}

void CallVideoRecorder::Frames::videoFrame(
		CallVideoSide side,
		CallVideoFrame frame) {
	if (frame.width <= 0
		|| frame.height <= 0
		|| frame.width > kMaxSide
		|| frame.height > kMaxSide) {
		return;
	}
	const auto now = crl::now();
	const auto lock = std::lock_guard(_mutex);
	if (_stopped || !shows(side)) {
		return;
	}
	auto &slot = _slots[Index(side)];
	std::swap(slot.frame, frame);
	slot.arrived = now;
	slot.serial = ++_serial;
}

auto CallVideoRecorder::Frames::snapshot() const -> Snapshot {
	const auto lock = std::lock_guard(_mutex);
	return { .slots = _slots, .layout = _layout, .stopped = _stopped };
}

void CallVideoRecorder::Frames::setLayout(CallVideoLayout layout) {
	auto dropped = std::array<CallVideoFrame, 2>();
	const auto lock = std::lock_guard(_mutex);
	if (!layout.outgoing) {
		std::swap(dropped[0], _slots[0].frame);
	}
	if (!layout.incoming) {
		std::swap(dropped[1], _slots[1].frame);
	}
	_layout = layout;
}

void CallVideoRecorder::Frames::setTimeline(crl::time start) {
	_timeline.store(start, std::memory_order_release);
}

crl::time CallVideoRecorder::Frames::timeline() const {
	return _timeline.load(std::memory_order_acquire);
}

void CallVideoRecorder::Frames::stop() {
	auto dropped = std::array<Slot, 2>();
	const auto lock = std::lock_guard(_mutex);
	_stopped = true;
	std::swap(dropped, _slots);
}

class CallVideoRecorder::Encoder final {
public:
	Encoder(
		crl::weak_on_queue<Encoder> weak,
		std::shared_ptr<Frames> frames,
		QString path,
		CallVideoQuality quality);

	[[nodiscard]] bool finish();

private:
	struct Side {
		FFmpeg::SwscalePointer scale;
		FFmpeg::FramePointer scaled;
		std::uint64_t serial = 0;
	};

	void tick();
	[[nodiscard]] bool open(QSize canvas);
	[[nodiscard]] bool compose(
		const Frames::Snapshot &snapshot,
		bool outgoing,
		bool incoming);
	[[nodiscard]] bool scale(
		Side &side,
		const CallVideoFrame &frame,
		QSize size);
	[[nodiscard]] bool encode(crl::time pts);
	[[nodiscard]] bool receive();
	[[nodiscard]] bool write(const AVPacket *packet);
	void fail(const QString &method);

	const std::shared_ptr<Frames> _frames;
	const QString _path;
	const CallVideoQuality _quality;
	const crl::time _period = 0;
	QFile _file;
	FFmpeg::CodecPointer _codec;
	FFmpeg::FramePointer _canvas;
	std::array<Side, 2> _sides;
	bool _shownOutgoing = false;
	bool _shownIncoming = false;
	crl::time _lastPts = -1;
	crl::time _drawnAt = 0;
	int _packets = 0;
	int _unflushed = 0;
	bool _failed = false;
	bool _finished = false;
	base::ConcurrentTimer _timer;

};

CallVideoRecorder::Encoder::Encoder(
	crl::weak_on_queue<Encoder> weak,
	std::shared_ptr<Frames> frames,
	QString path,
	CallVideoQuality quality)
: _frames(std::move(frames))
, _path(std::move(path))
, _quality(quality)
, _period(std::max(1000 / std::max(quality.fps, 1), 1))
, _timer(weak, [=] { tick(); }) {
	_timer.callOnce(_period);
}

void CallVideoRecorder::Encoder::tick() {
	if (_failed || _finished) {
		return;
	}
	_timer.callOnce(_period);
	const auto start = _frames->timeline();
	if (!start) {
		return;
	}
	const auto snapshot = _frames->snapshot();
	if (snapshot.stopped) {
		return;
	}
	const auto &out = snapshot.slots[0];
	const auto &in = snapshot.slots[1];
	const auto outgoing = snapshot.layout.outgoing && out.frame.width > 0;
	const auto incoming = snapshot.layout.incoming && in.frame.width > 0;
	if (!_codec) {
		if (!outgoing && !incoming) {
			return;
		}
		const auto &big = incoming ? in.frame : out.frame;
		const auto canvas = (big.width > big.height)
			? QSize(_quality.longSide, _quality.shortSide)
			: QSize(_quality.shortSide, _quality.longSide);
		if (!open(canvas) || !encode(0)) {
			return;
		}
	}
	const auto fresh = [&](const Frames::Slot &slot, int index) {
		return (slot.serial != _sides[index].serial);
	};
	const auto freshOutgoing = outgoing && fresh(out, 0);
	const auto freshIncoming = incoming && fresh(in, 1);
	const auto changed = freshOutgoing
		|| freshIncoming
		|| (outgoing != _shownOutgoing)
		|| (incoming != _shownIncoming);
	const auto now = crl::now();
	if (!changed && now - _drawnAt < kRepeatEach) {
		return;
	} else if (changed) {
		if (!compose(snapshot, outgoing, incoming)) {
			return;
		}
		_sides[0].serial = out.serial;
		_sides[1].serial = in.serial;
		_shownOutgoing = outgoing;
		_shownIncoming = incoming;
	}
	auto at = (freshOutgoing || freshIncoming) ? crl::time(0) : now;
	if (freshOutgoing) {
		at = std::max(at, out.arrived);
	}
	if (freshIncoming) {
		at = std::max(at, in.arrived);
	}
	_drawnAt = now;
	[[maybe_unused]] const auto encoded = encode(at - start);
}

bool CallVideoRecorder::Encoder::open(QSize canvas) {
	auto codec = avcodec_find_encoder_by_name("libopenh264");
	if (!codec) {
		codec = avcodec_find_encoder(AV_CODEC_ID_H264);
	}
	if (!codec) {
		fail(u"avcodec_find_encoder"_q);
		return false;
	}
	_codec = FFmpeg::CodecPointer(avcodec_alloc_context3(codec));
	if (!_codec) {
		fail(u"avcodec_alloc_context3"_q);
		return false;
	}
	_codec->codec_type = AVMEDIA_TYPE_VIDEO;
	_codec->width = canvas.width();
	_codec->height = canvas.height();
	_codec->pix_fmt = AV_PIX_FMT_YUV420P;
	_codec->time_base = kTimeBase;
	_codec->framerate = AVRational{ _quality.fps, 1 };
	_codec->bit_rate = _quality.bitrate;
	_codec->gop_size = _quality.fps * 2;
	_codec->max_b_frames = 0;
	_codec->color_range = AVCOL_RANGE_MPEG;
	_codec->color_primaries = AVCOL_PRI_SMPTE170M;
	_codec->color_trc = AVCOL_TRC_SMPTE170M;
	_codec->colorspace = AVCOL_SPC_SMPTE170M;
	_codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
	const auto error = FFmpeg::AvErrorWrap(avcodec_open2(
		_codec.get(),
		codec,
		nullptr));
	if (error) {
		FFmpeg::LogError(u"avcodec_open2"_q, error, u"call video"_q);
		fail(u"avcodec_open2"_q);
		return false;
	} else if (_codec->extradata_size <= 0
		|| _codec->extradata_size > kMaxExtradata) {
		fail(u"extradata"_q);
		return false;
	}

	_canvas = FFmpeg::MakeFramePointer();
	if (!_canvas) {
		fail(u"av_frame_alloc"_q);
		return false;
	}
	_canvas->width = canvas.width();
	_canvas->height = canvas.height();
	_canvas->format = AV_PIX_FMT_YUV420P;
	if (av_frame_get_buffer(_canvas.get(), 0) < 0) {
		fail(u"av_frame_get_buffer"_q);
		return false;
	}
	FillBlack(_canvas.get());

	_file.setFileName(_path);
	if (!_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		fail(u"open"_q);
		return false;
	}
	auto header = QByteArray(kMagic.data(), int(kMagic.size()));
	Append32(header, canvas.width());
	Append32(header, canvas.height());
	Append32(header, _codec->extradata_size);
	header.append(
		reinterpret_cast<const char*>(_codec->extradata),
		_codec->extradata_size);
	if (_file.write(header) != header.size() || !_file.flush()) {
		fail(u"write"_q);
		return false;
	}
	return true;
}

bool CallVideoRecorder::Encoder::compose(
		const Frames::Snapshot &snapshot,
		bool outgoing,
		bool incoming) {
	if (av_frame_make_writable(_canvas.get()) < 0) {
		fail(u"av_frame_make_writable"_q);
		return false;
	}
	FillBlack(_canvas.get());
	const auto width = _canvas->width;
	const auto height = _canvas->height;
	const auto mirror = snapshot.layout.mirrorOutgoing;
	if (outgoing || incoming) {
		const auto index = incoming ? 1 : 0;
		const auto &frame = snapshot.slots[index].frame;
		const auto size = FitSize(
			QSize(frame.width, frame.height),
			QSize(width, height));
		const auto rect = QRect(
			QPoint(
				Even((width - size.width()) / 2),
				Even((height - size.height()) / 2)),
			size);
		if (scale(_sides[index], frame, size)) {
			const auto mirrored = mirror && !incoming;
			const auto scaled = _sides[index].scaled.get();
			Blit(scaled, _canvas.get(), rect, mirrored, 0);
		}
	}
	if (outgoing && incoming) {
		const auto &frame = snapshot.slots[0].frame;
		const auto limit = std::max(width, height) * 3 / 10;
		const auto size = FitSize(
			QSize(frame.width, frame.height),
			QSize(
				std::min(limit, width * 45 / 100),
				std::min(limit, height * 45 / 100)));
		const auto margin = Even(std::min(width, height) / 30);
		const auto rect = QRect(
			QPoint(
				Even(width - margin - size.width()),
				Even(height - margin - size.height())),
			size);
		const auto radius = std::min(
			std::min(width, height) * 28 / 720,
			std::min(size.width(), size.height()) / 2);
		if (scale(_sides[0], frame, size)) {
			const auto scaled = _sides[0].scaled.get();
			Blit(scaled, _canvas.get(), rect, mirror, radius);
		}
	}
	return true;
}

bool CallVideoRecorder::Encoder::scale(
		Side &side,
		const CallVideoFrame &frame,
		QSize size) {
	side.scale = FFmpeg::MakeSwscalePointer(
		QSize(frame.width, frame.height),
		AV_PIX_FMT_YUV420P,
		size,
		AV_PIX_FMT_YUV420P,
		&side.scale);
	if (!side.scale) {
		return false;
	}
	if (!side.scaled
		|| side.scaled->width != size.width()
		|| side.scaled->height != size.height()) {
		side.scaled = FFmpeg::MakeFramePointer();
		if (!side.scaled) {
			return false;
		}
		side.scaled->width = size.width();
		side.scaled->height = size.height();
		side.scaled->format = AV_PIX_FMT_YUV420P;
		if (av_frame_get_buffer(side.scaled.get(), 0) < 0) {
			side.scaled = nullptr;
			return false;
		}
	}
	const uint8_t *data[4] = { frame.y, frame.u, frame.v, nullptr };
	const int linesize[4] = {
		frame.strideY,
		frame.strideU,
		frame.strideV,
		0,
	};
	return sws_scale(
		side.scale.get(),
		data,
		linesize,
		0,
		frame.height,
		side.scaled->data,
		side.scaled->linesize) > 0;
}

bool CallVideoRecorder::Encoder::encode(crl::time pts) {
	pts = std::max(pts, _lastPts + 1);
	_lastPts = pts;
	_canvas->pts = pts;
	_canvas->pict_type = (_packets > 0)
		? AV_PICTURE_TYPE_NONE
		: AV_PICTURE_TYPE_I;
	const auto error = FFmpeg::AvErrorWrap(avcodec_send_frame(
		_codec.get(),
		_canvas.get()));
	if (error) {
		FFmpeg::LogError(u"avcodec_send_frame"_q, error, u"call video"_q);
		fail(u"avcodec_send_frame"_q);
		return false;
	}
	return receive();
}

bool CallVideoRecorder::Encoder::receive() {
	auto packet = av_packet_alloc();
	if (!packet) {
		fail(u"av_packet_alloc"_q);
		return false;
	}
	const auto guard = gsl::finally([&] {
		av_packet_free(&packet);
	});
	while (true) {
		const auto error = FFmpeg::AvErrorWrap(avcodec_receive_packet(
			_codec.get(),
			packet));
		if (error.code() == AVERROR(EAGAIN)
			|| error.code() == AVERROR_EOF) {
			return true;
		} else if (error) {
			FFmpeg::LogError(
				u"avcodec_receive_packet"_q,
				error,
				u"call video"_q);
			fail(u"avcodec_receive_packet"_q);
			return false;
		}
		const auto written = write(packet);
		av_packet_unref(packet);
		if (!written) {
			fail(u"write"_q);
			return false;
		}
	}
}

bool CallVideoRecorder::Encoder::write(const AVPacket *packet) {
	if (packet->size <= 0) {
		return true;
	} else if (packet->size > kMaxPacket) {
		return false;
	}
	const auto key = (packet->flags & AV_PKT_FLAG_KEY) != 0;
	auto record = QByteArray();
	record.reserve(kRecordSize);
	Append64(record, (packet->pts != AV_NOPTS_VALUE) ? packet->pts : 0);
	Append32(record, packet->size);
	Append32(record, key ? kKeyFlag : 0);
	if (_file.write(record) != record.size()
		|| (_file.write(
			reinterpret_cast<const char*>(packet->data),
			packet->size) != packet->size)) {
		return false;
	}
	++_packets;
	if (key || ++_unflushed >= kFlushEach) {
		_unflushed = 0;
		return _file.flush();
	}
	return true;
}

void CallVideoRecorder::Encoder::fail(const QString &method) {
	if (_failed) {
		return;
	}
	_failed = true;
	_timer.cancel();
	FFmpeg::LogError(method, u"call video recording stopped"_q);
}

bool CallVideoRecorder::Encoder::finish() {
	_finished = true;
	_timer.cancel();
	if (_codec && !_failed) {
		const auto error = FFmpeg::AvErrorWrap(avcodec_send_frame(
			_codec.get(),
			nullptr));
		if (error) {
			FFmpeg::LogError(
				u"avcodec_send_frame"_q,
				error,
				u"call video"_q);
			fail(u"avcodec_send_frame"_q);
		} else {
			[[maybe_unused]] const auto received = receive();
		}
	}
	if (_file.isOpen()) {
		if (!_file.flush()) {
			fail(u"flush"_q);
		}
		_file.close();
	}
	_codec = nullptr;
	_canvas = nullptr;
	_sides = {};
	const auto result = !_failed && (_packets > 1);
	if (!result) {
		QFile::remove(_path);
	}
	return result;
}

CallVideoRecorder::CallVideoRecorder(
	const QString &streamPath,
	CallVideoQuality quality)
: _frames(std::make_shared<Frames>())
, _encoder(_frames, streamPath, std::move(quality)) {
}

CallVideoRecorder::~CallVideoRecorder() = default;

std::shared_ptr<CallVideoSink> CallVideoRecorder::sink() const {
	return _frames;
}

void CallVideoRecorder::setLayout(CallVideoLayout layout) {
	_frames->setLayout(layout);
}

void CallVideoRecorder::setTimeline(crl::time start) {
	_frames->setTimeline(start);
}

void CallVideoRecorder::stop() {
	_frames->stop();
}

bool CallVideoRecorder::finish() {
	auto result = false;
	_encoder.with_sync([&](Encoder &encoder) {
		result = encoder.finish();
	});
	return result;
}

CallVideoStream::CallVideoStream(const QString &path) : _file(path) {
	if (!_file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto header = _file.read(kHeaderSize);
	if (header.size() != kHeaderSize
		|| memcmp(header.constData(), kMagic.data(), kMagic.size())) {
		return;
	}
	const auto width = Read32(header.constData() + 4);
	const auto height = Read32(header.constData() + 8);
	const auto extradata = Read32(header.constData() + 12);
	if (width <= 0
		|| height <= 0
		|| width > kMaxSide
		|| height > kMaxSide
		|| extradata <= 0
		|| extradata > kMaxExtradata) {
		return;
	}
	_extradata = _file.read(extradata);
	if (_extradata.size() != extradata) {
		return;
	}
	_size = QSize(width, height);
	_valid = true;
}

bool CallVideoStream::valid() const {
	return _valid;
}

QSize CallVideoStream::size() const {
	return _size;
}

const QByteArray &CallVideoStream::extradata() const {
	return _extradata;
}

bool CallVideoStream::read(CallVideoPacket &packet) {
	if (!_valid) {
		return false;
	}
	const auto record = _file.read(kRecordSize);
	if (record.size() != kRecordSize) {
		return false;
	}
	const auto size = Read32(record.constData() + 8);
	if (size <= 0 || size > kMaxPacket) {
		return false;
	}
	auto data = _file.read(size);
	if (data.size() != size) {
		return false;
	}
	packet.pts = crl::time(Read64(record.constData()));
	packet.key = (Read32(record.constData() + 12) & kKeyFlag) != 0;
	packet.data = std::move(data);
	return true;
}

} // namespace Fenix
