/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

#include <crl/crl_object_on_queue.h>

#include <QtCore/QFile>

namespace Fenix {

class CallVideoSink;

struct CallVideoQuality {
	int longSide = 0;
	int shortSide = 0;
	int fps = 0;
	int bitrate = 0;
};

struct CallVideoLayout {
	bool outgoing = false;
	bool incoming = false;
	bool mirrorOutgoing = true;
};

class CallVideoRecorder final {
public:
	CallVideoRecorder(const QString &streamPath, CallVideoQuality quality);
	~CallVideoRecorder();

	[[nodiscard]] std::shared_ptr<CallVideoSink> sink() const;
	void setLayout(CallVideoLayout layout);
	void setTimeline(crl::time start);
	void stop();

	// Waits for the encoder's queue, so never call it on the main thread.
	[[nodiscard]] bool finish();

private:
	class Frames;
	class Encoder;

	const std::shared_ptr<Frames> _frames;
	crl::object_on_queue<Encoder> _encoder;

};

struct CallVideoPacket {
	crl::time pts = 0;
	bool key = false;
	QByteArray data;
};

class CallVideoStream final {
public:
	explicit CallVideoStream(const QString &path);

	[[nodiscard]] bool valid() const;
	[[nodiscard]] QSize size() const;
	[[nodiscard]] const QByteArray &extradata() const;
	[[nodiscard]] bool read(CallVideoPacket &packet);

private:
	QFile _file;
	QSize _size;
	QByteArray _extradata;
	bool _valid = false;

};

} // namespace Fenix
