/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/call_recording_button.h"

#include "fenix/call_recording.h"
#include "lang/lang_keys.h"
#include "ui/painter.h"
#include "ui/text/format_values.h"

#include "styles/style_calls.h"
#include "styles/style_fenix.h"

namespace Fenix {
namespace {

constexpr auto kTimerPeriod = crl::time(500);

} // namespace

CallRecordButton::CallRecordButton(
	QWidget *parent,
	Fn<Calls::Call*()> call,
	std::shared_ptr<Ui::Show> show)
: AbstractButton(parent)
, _call(std::move(call))
, _show(std::move(show))
, _timer([=] { updateText(); }) {
	setClickedCallback([=] {
		if (const auto call = _call()) {
			ToggleCallRecording(call, _show);
		}
	});
	CallRecordingChanges(
	) | rpl::on_next([=] {
		refresh();
	}, lifetime());
	refresh();
}

void CallRecordButton::setControlsShown(float64 shown) {
	if (_controlsShown != shown) {
		_controlsShown = shown;
		updateMouse();
		update();
	}
}

int CallRecordButton::space() const {
	return isHidden() ? 0 : (height() + st::novagramCallRecordSkip);
}

void CallRecordButton::refresh() {
	const auto call = _call();
	_recording = CallRecordingActive();
	if (_recording) {
		_timer.callEach(kTimerPeriod);
	} else {
		_timer.cancel();
	}
	updateText();
	updateMouse();
	setVisible(_recording || (call && CallRecordingAvailable(call)));
	update();
}

void CallRecordButton::updateText() {
	const auto started = CallRecordingStartedAt();
	const auto seconds = (_recording && started)
		? ((crl::now() - started) / 1000)
		: 0;
	const auto text = _recording
		? (u"REC "_q + Ui::FormatDurationText(seconds))
		: tr::lng_fenix_callrec_record(tr::now);
	setAccessibleName(_recording
		? tr::lng_fenix_callrec_stop(tr::now)
		: tr::lng_fenix_callrec_record(tr::now));
	if (_text == text) {
		return;
	}
	_text = text;
	const auto &font = st::novagramCallRecordFont;
	const auto was = width();
	const auto now = st::novagramCallRecordPadding * 2
		+ st::novagramCallRecordDot
		+ st::novagramCallRecordGap
		+ font->width(_text);
	resize(now, st::novagramCallRecordHeight);
	if (was > 0 && was != now) {
		move(x() - (now - was) / 2, y());
	}
	update();
}

void CallRecordButton::updateMouse() {
	setAttribute(
		Qt::WA_TransparentForMouseEvents,
		!_recording && _controlsShown < 0.5);
}

void CallRecordButton::onStateChanged(State was, StateChangeSource source) {
	update();
}

void CallRecordButton::paintEvent(QPaintEvent *e) {
	const auto opacity = _recording ? 1. : _controlsShown;
	if (opacity <= 0.) {
		return;
	}
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	p.setOpacity(opacity);
	p.setPen(Qt::NoPen);

	const auto radius = height() / 2.;
	p.setBrush(_recording ? st::callHangupBg : st::callIconBg);
	p.drawRoundedRect(rect(), radius, radius);
	if (isOver() || isDown()) {
		p.setBrush(st::callIconBg);
		p.drawRoundedRect(rect(), radius, radius);
	}

	const auto padding = st::novagramCallRecordPadding;
	const auto dot = st::novagramCallRecordDot;
	p.setBrush(_recording ? st::callNameFg : st::callHangupBg);
	p.drawEllipse(QRectF(padding, (height() - dot) / 2., dot, dot));

	const auto &font = st::novagramCallRecordFont;
	p.setFont(font);
	p.setPen(st::callNameFg);
	p.drawText(
		padding + dot + st::novagramCallRecordGap,
		(height() - font->height) / 2 + font->ascent,
		_text);
}

} // namespace Fenix
