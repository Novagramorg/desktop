/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

namespace Fenix::UzTranslit {

enum class Script {
	Cyrillic,
	Latin,
	None,
};

enum class LatinAlphabet {
	Current,
	New,
};

enum class Target {
	Cyrillic,
	Latin,
	NewLatin,
};

struct Range {
	int from = 0;
	int till = 0;
};
using Ranges = std::vector<Range>;

inline constexpr auto kTurnedComma = QChar(char16_t(0x02BB));
inline constexpr auto kApostrophe = QChar(char16_t(0x02BC));

class Result final {
public:
	Result(QString source, QString text, std::vector<int> map);

	[[nodiscard]] const QString &source() const;
	[[nodiscard]] const QString &text() const;
	[[nodiscard]] bool changed() const;
	[[nodiscard]] int mapIndex(int sourceIndex) const;
	[[nodiscard]] int sourceIndex(int resultIndex) const;

private:
	QString _source;
	QString _text;
	std::vector<int> _map;

};

[[nodiscard]] Script Detect(const QString &text, const Ranges &keep = {});
[[nodiscard]] bool IsConvertible(const QString &text, const Ranges &keep = {});
[[nodiscard]] bool IsConvertibleByChoice(
	const QString &text,
	const Ranges &keep = {});
[[nodiscard]] bool IsUzbek(const QString &text, const Ranges &keep = {});
[[nodiscard]] Ranges MarkdownCodeRanges(const QString &text);
[[nodiscard]] LatinAlphabet DetectLatinAlphabet(
	const QString &text,
	const Ranges &keep = {});

[[nodiscard]] Result ToLatin(
	const QString &text,
	LatinAlphabet alphabet = LatinAlphabet::Current,
	const Ranges &keep = {});
[[nodiscard]] Result ToCyrillic(
	const QString &text,
	const Ranges &keep = {},
	std::optional<LatinAlphabet> alphabet = std::nullopt);
[[nodiscard]] Result ToLatinAlphabet(
	const QString &text,
	LatinAlphabet target,
	const Ranges &keep = {});
[[nodiscard]] Result ToScript(
	const QString &text,
	Target target,
	const Ranges &keep = {});

} // namespace Fenix::UzTranslit
