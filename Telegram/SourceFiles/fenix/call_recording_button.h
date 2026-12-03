/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

#include "base/timer.h"
#include "ui/abstract_button.h"

namespace Calls {
class Call;
} // namespace Calls

namespace Ui {
class Show;
} // namespace Ui

namespace Fenix {

class CallRecordButton final : public Ui::AbstractButton {
public:
	CallRecordButton(
		QWidget *parent,
		Fn<Calls::Call*()> call,
		std::shared_ptr<Ui::Show> show);

	void setControlsShown(float64 shown);
	void refresh();
	[[nodiscard]] int space() const;

protected:
	void paintEvent(QPaintEvent *e) override;
	void onStateChanged(State was, StateChangeSource source) override;

private:
	void updateText();
	void updateMouse();

	const Fn<Calls::Call*()> _call;
	const std::shared_ptr<Ui::Show> _show;
	base::Timer _timer;
	QString _text;
	float64 _controlsShown = 1.;
	bool _recording = false;

};

} // namespace Fenix
