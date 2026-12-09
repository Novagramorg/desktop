/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/translit/uz_translit.h"

#include "fenix/translit/uz_language_check.h"
#include "fenix/translit/uz_translit_dict.h"

namespace Fenix::UzTranslit {
namespace {

constexpr auto kNewLetters = std::u16string_view(u"öÖğĞşŞçÇ");
constexpr auto kLatinExtra = std::u16string_view(u"şŞçÇğĞḡḠǧǦōŌöÖ");
constexpr auto kApostrophes = std::u16string_view(u"'`´ʻʼ‘’ʹˊ");
constexpr auto kCyrillicVowels = std::u16string_view(u"аеёиоуэюяўыіїєүұәө");
constexpr auto kDictPrefixMin = 5;

using Mask = std::vector<char>;

struct LatinUnit {
	QString c;
	int start = 0;
	int end = 0;
	bool upper = false;
};
using LatinUnits = std::vector<LatinUnit>;

[[nodiscard]] bool Contains(std::u16string_view list, char16_t c) {
	return list.find(c) != std::u16string_view::npos;
}

[[nodiscard]] bool IsLatin(QChar c) {
	const auto u = c.unicode();
	return (u >= u'a' && u <= u'z')
		|| (u >= u'A' && u <= u'Z')
		|| Contains(kLatinExtra, u);
}

[[nodiscard]] bool IsCyrillic(QChar c) {
	return (c.unicode() >= 0x0400) && (c.unicode() <= 0x04FF) && c.isLetter();
}

[[nodiscard]] bool IsApostrophe(QChar c) {
	return Contains(kApostrophes, c.unicode());
}

[[nodiscard]] bool IsCyrillicVowel(QChar c) {
	return Contains(kCyrillicVowels, c.unicode());
}

[[nodiscard]] const QString &OU() {
	static const auto result = u"o"_q + kTurnedComma;
	return result;
}

[[nodiscard]] const QString &GU() {
	static const auto result = u"g"_q + kTurnedComma;
	return result;
}

[[nodiscard]] const QString &AP() {
	static const auto result = QString(kApostrophe);
	return result;
}

[[nodiscard]] const QRegularExpression &ProtectedRegex() {
	static const auto result = QRegularExpression(
		uR"((?:https?://|www\.|tg://)\S+)"_q
		+ uR"(|[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)+)"_q
		+ uR"(|(?<![\p{L}\p{N}_])[@#$/][\p{L}\p{N}_]+)"_q
		+ uR"(|(?<![\p{L}\p{N}_.-])[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.)"_q
		+ uR"((?:uz|com|ru|org|net|io|me|info|app|dev|edu|gov|tj|kz|kg|tv|co))"_q
		+ uR"((?![\p{L}\p{N}_])(?:/\S*)?)"_q,
		QRegularExpression::CaseInsensitiveOption);
	return result;
}

[[nodiscard]] const QRegularExpression &MarkdownCodeRegex() {
	static const auto result = QRegularExpression(
		uR"(```[\s\S]*?```|`[^`]+`)"_q);
	return result;
}

[[nodiscard]] const QRegularExpression &SuffixRegex() {
	static const auto result = QRegularExpression(
		QRegularExpression::anchoredPattern(
			u"(?:lar)?(?:imiz|ingiz|lari|miz|ngiz|im|ing|i|si|m|ng)?"_q
			+ u"(?:ning|ni|ga|ka|qa|da|dan|dagi|gacha|cha|dek|day|li|siz|chi)?"_q
			+ u"(?:mi|ku|u|yu|da|ham|gina)?"_q));
	return result;
}

[[nodiscard]] const QRegularExpression &RomanRegex() {
	static const auto result = QRegularExpression(
		QRegularExpression::anchoredPattern(
			u"M{0,3}(?:CM|CD|D?C{0,3})(?:XC|XL|L?X{0,3})(?:IX|IV|V?I{0,3})"_q));
	return result;
}

[[nodiscard]] bool SuffixMatches(const QString &rest) {
	return SuffixRegex().match(rest).hasMatch();
}

[[nodiscard]] Mask ProtectedMask(const QString &text, const Ranges &keep) {
	const auto n = int(text.size());
	auto mask = Mask(n, 0);
	auto i = ProtectedRegex().globalMatch(text);
	while (i.hasNext()) {
		const auto m = i.next();
		const auto till = std::min(int(m.capturedEnd()), n);
		for (auto k = int(m.capturedStart()); k < till; ++k) {
			mask[k] = 1;
		}
	}
	for (const auto &range : keep) {
		const auto from = std::max(0, range.from);
		const auto till = std::min(n, range.till);
		for (auto k = from; k < till; ++k) {
			mask[k] = 1;
		}
	}
	return mask;
}

[[nodiscard]] LatinAlphabet LatinAlphabetOf(
		const QString &text,
		const Mask &mask) {
	for (auto i = 0; i != text.size(); ++i) {
		if (!mask[i] && Contains(kNewLetters, text[i].unicode())) {
			return LatinAlphabet::New;
		}
	}
	return LatinAlphabet::Current;
}

class Out final {
public:
	explicit Out(int n) : _map(n + 1, 0) {
		_text.reserve(n + n / 4 + 8);
	}

	void copy(int i, QChar c) {
		_map[i] = int(_text.size());
		_text.append(c);
	}

	void unit(int start, int end, const QString &s) {
		_map[start] = int(_text.size());
		_text.append(s);
		for (auto j = start + 1; j < end; ++j) {
			_map[j] = int(_text.size());
		}
	}

	[[nodiscard]] Result finish(const QString &source) {
		_map[source.size()] = int(_text.size());
		return Result(source, std::move(_text), std::move(_map));
	}

private:
	QString _text;
	std::vector<int> _map;

};

[[nodiscard]] bool IsAllCaps(const QString &t, int s, int e) {
	auto letters = 0;
	for (auto k = s; k < e; ++k) {
		const auto c = t[k];
		if (!c.isLetter() || c == kTurnedComma || c == kApostrophe) {
			continue;
		} else if (!c.isUpper()) {
			return false;
		}
		++letters;
	}
	return letters >= 2;
}

[[nodiscard]] QString CaseLatin(
		const QString &latin,
		bool upper,
		bool fullUpper) {
	if (!upper || latin.isEmpty()) {
		return latin;
	} else if (fullUpper || latin.size() == 1) {
		return latin.toUpper();
	}
	return latin[0].toUpper() + latin.mid(1);
}

[[nodiscard]] QString CaseCyrillic(
		const QString &cyrillic,
		bool upper,
		bool allCaps) {
	if (cyrillic.isEmpty()) {
		return cyrillic;
	} else if (allCaps) {
		return cyrillic.toUpper();
	} else if (upper) {
		return cyrillic[0].toUpper() + cyrillic.mid(1);
	}
	return cyrillic;
}

[[nodiscard]] QString FromView(std::u16string_view view) {
	return QString(
		reinterpret_cast<const QChar*>(view.data()),
		qsizetype(view.size()));
}

[[nodiscard]] std::u16string_view C2L(char16_t c) {
	switch (c) {
	case u'а': return u"a";
	case u'б': return u"b";
	case u'в': return u"v";
	case u'г': return u"g";
	case u'д': return u"d";
	case u'ж': return u"j";
	case u'з': return u"z";
	case u'и': return u"i";
	case u'й': return u"y";
	case u'к': return u"k";
	case u'л': return u"l";
	case u'м': return u"m";
	case u'н': return u"n";
	case u'о': return u"o";
	case u'п': return u"p";
	case u'р': return u"r";
	case u'с': return u"s";
	case u'т': return u"t";
	case u'у': return u"u";
	case u'ф': return u"f";
	case u'х': return u"x";
	case u'ч': return u"ch";
	case u'ш': return u"sh";
	case u'щ': return u"sh";
	case u'ы': return u"i";
	case u'э': return u"e";
	case u'ё': return u"yo";
	case u'ю': return u"yu";
	case u'я': return u"ya";
	case u'ў': return u"oʻ";
	case u'қ': return u"q";
	case u'ғ': return u"gʻ";
	case u'ҳ': return u"h";
	case u'і': return u"i";
	case u'ї': return u"yi";
	case u'є': return u"ye";
	case u'ң': return u"ng";
	case u'ү': return u"u";
	case u'ұ': return u"u";
	case u'ә': return u"a";
	case u'ө': return u"o";
	}
	return {};
}

[[nodiscard]] std::u16string_view C2LNew(char16_t c) {
	switch (c) {
	case u'ш': return u"ş";
	case u'щ': return u"ş";
	case u'ч': return u"ç";
	case u'ў': return u"ö";
	case u'ғ': return u"ğ";
	}
	return {};
}

[[nodiscard]] QString Tse(const QString &w, int k, int prefixLength) {
	if (k + 1 < w.size() && w[k + 1].unicode() == u'ц') {
		return QString();
	} else if (k == prefixLength) {
		return u"s"_q;
	}
	const auto p = (k > 0) ? w[k - 1] : QChar(u' ');
	const auto before = (p.unicode() == u'ц')
		? ((k >= 2) ? w[k - 2] : QChar(u' '))
		: p;
	return IsCyrillicVowel(before) ? u"ts"_q : u"s"_q;
}

void CyrillicWord(
		const QString &t,
		int s,
		int e,
		bool newAlphabet,
		Out &out) {
	auto w = QString();
	w.reserve(e - s);
	for (auto k = s; k < e; ++k) {
		w.append(t[k].toLower());
	}
	const auto length = int(w.size());
	const auto allCaps = IsAllCaps(t, s, e);
	auto from = 0;
	for (const auto &[stem, latin] : Dict::CyrillicStems(w[0])) {
		if (w.startsWith(stem)) {
			const auto spelled = newAlphabet
				? ToLatinAlphabet(latin, LatinAlphabet::New).text()
				: latin;
			out.unit(
				s,
				s + int(stem.size()),
				CaseLatin(spelled, t[s].isUpper(), allCaps));
			from = int(stem.size());
			break;
		}
	}
	const auto prefixLength = w.startsWith(u"анти"_q)
		? 4
		: (w.startsWith(u"эпи"_q) || w.startsWith(u"гео"_q))
		? 3
		: -1;
	for (auto k = from; k < length; ++k) {
		const auto c = w[k].unicode();
		const auto prev = (k > 0) ? w[k - 1] : QChar(u' ');
		const auto next = (k + 1 < length) ? w[k + 1].unicode() : u' ';
		auto latin = QString();
		switch (c) {
		case u'е':
			latin = (k == 0
				|| IsCyrillicVowel(prev)
				|| prev.unicode() == u'ъ'
				|| prev.unicode() == u'ь')
				? u"ye"_q
				: u"e"_q;
			break;
		case u'ц': latin = Tse(w, k, prefixLength); break;
		case u'ь': latin = (next == u'о') ? u"y"_q : QString(); break;
		case u'ъ': latin = (next == u'е') ? QString() : AP(); break;
		case u'с':
			latin = (next == u'ҳ' && !newAlphabet)
				? (u"s"_q + kApostrophe)
				: u"s"_q;
			break;
		default: {
			auto mapped = newAlphabet ? C2LNew(c) : std::u16string_view();
			if (mapped.empty()) {
				mapped = C2L(c);
			}
			latin = mapped.empty() ? QString(t[s + k]) : FromView(mapped);
		} break;
		}
		const auto upper = t[s + k].isUpper();
		const auto fullUpper = allCaps
			|| (k + 1 < length && t[s + k + 1].isUpper())
			|| (k + 1 == length && k > 0 && t[s + k - 1].isUpper());
		out.unit(s + k, s + k + 1, CaseLatin(latin, upper, fullUpper));
	}
}

[[nodiscard]] int LatinWordEnd(const QString &text, int i, const Mask &mask) {
	const auto n = int(text.size());
	auto j = i + 1;
	while (j < n && !mask[j]) {
		const auto c = text[j];
		if (IsLatin(c)) {
			++j;
			continue;
		} else if (IsApostrophe(c)) {
			const auto p = text[j - 1].unicode();
			const auto after = (j + 1 < n && !mask[j + 1])
				? text[j + 1]
				: QChar(u' ');
			if (IsLatin(after)
				|| p == u'o'
				|| p == u'O'
				|| p == u'g'
				|| p == u'G') {
				++j;
				continue;
			}
		}
		break;
	}
	return j;
}

[[nodiscard]] bool IsForeignLatinWord(const QString &t, int s, int e) {
	for (auto k = s; k < e; ++k) {
		const auto c = t[k];
		const auto u = c.unicode();
		if (u == u'w' || u == u'W') {
			return true;
		} else if ((u == u'c' || u == u'C')
			&& !(k + 1 < e
				&& (t[k + 1].unicode() == u'h'
					|| t[k + 1].unicode() == u'H'))) {
			return true;
		} else if (k > s && c.isUpper() && t[k - 1].isLower()) {
			return true;
		}
	}
	return (e - s >= 2) && RomanRegex().match(t.mid(s, e - s)).hasMatch();
}

[[nodiscard]] LatinUnits SplitLatinUnits(
		const QString &t,
		int s,
		int e,
		bool newSh) {
	auto result = LatinUnits();
	result.reserve(e - s);
	auto i = s;
	while (i < e) {
		const auto ch = t[i];
		const auto c = ch.toLower().unicode();
		const auto n1 = (i + 1 < e) ? t[i + 1].toLower() : QChar(u' ');
		const auto n2 = (i + 2 < e) ? t[i + 2] : QChar(u' ');
		const auto next = n1.unicode();
		auto length = 1;
		auto canon = QString();
		if ((c == u'o' || c == u'g') && IsApostrophe(n1)) {
			length = 2;
			canon = (c == u'o') ? OU() : GU();
		} else if (c == u'ö' || c == u'ō') {
			canon = OU();
		} else if (c == u'ğ' || c == u'ḡ' || c == u'ǧ') {
			canon = GU();
		} else if (c == u'ş') {
			canon = u"sh"_q;
		} else if (c == u'ç') {
			canon = u"ch"_q;
		} else if (c == u's' && next == u'h' && !newSh) {
			length = 2;
			canon = u"sh"_q;
		} else if (c == u'c' && next == u'h') {
			length = 2;
			canon = u"ch"_q;
		} else if (c == u'y'
			&& (next == u'a'
				|| next == u'u'
				|| next == u'e'
				|| (next == u'o' && !IsApostrophe(n2)))) {
			length = 2;
			canon = u"y"_q + n1;
		} else if (IsApostrophe(ch)) {
			canon = AP();
		} else {
			canon = QString(QChar(c));
		}
		result.push_back({
			.c = std::move(canon),
			.start = i,
			.end = i + length,
			.upper = ch.isUpper(),
		});
		i += length;
	}
	return result;
}

[[nodiscard]] bool IsLatinVowelUnit(const QString *unit) {
	if (!unit) {
		return false;
	}
	static const auto kVowels = QSet<QString>{
		u"a"_q, u"e"_q, u"i"_q, u"o"_q, u"u"_q, OU(),
		u"yo"_q, u"yu"_q, u"ya"_q, u"ye"_q,
	};
	return kVowels.contains(*unit);
}

[[nodiscard]] const QString *UnitAt(const LatinUnits &us, int j) {
	return (j >= 0 && j < int(us.size())) ? &us[j].c : nullptr;
}

[[nodiscard]] bool UnitIs(const LatinUnits &us, int j, QStringView value) {
	const auto unit = UnitAt(us, j);
	return unit && (*unit == value);
}

[[nodiscard]] bool TsIsTse(const LatinUnits &us, int t) {
	const auto before = UnitAt(us, t - 1);
	return before
		&& UnitIs(us, t, u"t")
		&& UnitIs(us, t + 1, u"s")
		&& IsLatinVowelUnit(before)
		&& UnitIs(us, t + 2, u"i")
		&& (UnitIs(us, t + 3, u"ya")
			|| (UnitIs(us, t + 3, u"o") && UnitIs(us, t + 4, u"n")));
}

[[nodiscard]] QString L2C(const QString &unit) {
	static const auto kMap = [] {
		auto map = QHash<QString, QString>{
			{ u"a"_q, u"а"_q }, { u"b"_q, u"б"_q }, { u"d"_q, u"д"_q },
			{ u"f"_q, u"ф"_q }, { u"g"_q, u"г"_q }, { u"h"_q, u"ҳ"_q },
			{ u"i"_q, u"и"_q }, { u"j"_q, u"ж"_q }, { u"k"_q, u"к"_q },
			{ u"l"_q, u"л"_q }, { u"m"_q, u"м"_q }, { u"n"_q, u"н"_q },
			{ u"o"_q, u"о"_q }, { u"p"_q, u"п"_q }, { u"q"_q, u"қ"_q },
			{ u"r"_q, u"р"_q }, { u"s"_q, u"с"_q }, { u"t"_q, u"т"_q },
			{ u"u"_q, u"у"_q }, { u"v"_q, u"в"_q }, { u"x"_q, u"х"_q },
			{ u"y"_q, u"й"_q }, { u"z"_q, u"з"_q }, { u"sh"_q, u"ш"_q },
			{ u"ch"_q, u"ч"_q }, { u"c"_q, u"ц"_q }, { u"w"_q, u"в"_q },
		};
		map.insert(OU(), u"ў"_q);
		map.insert(GU(), u"ғ"_q);
		return map;
	}();
	const auto i = kMap.constFind(unit);
	return (i != kMap.cend()) ? i.value() : unit;
}

[[nodiscard]] QString UnitToCyrillic(const LatinUnits &us, int k) {
	const auto &u = us[k].c;
	const auto prev = UnitAt(us, k - 1);
	const auto is = [&](int index, QStringView value) {
		return UnitIs(us, index, value);
	};
	if (u == u"e") {
		return (!prev || IsLatinVowelUnit(prev)) ? u"э"_q : u"е"_q;
	} else if (u == u"ye") {
		if (!prev || IsLatinVowelUnit(prev) || *prev == AP()) {
			return u"е"_q;
		} else if (*prev == u"b"
			|| *prev == u"d"
			|| *prev == u"s"
			|| *prev == u"z") {
			return u"ъе"_q;
		}
		return u"ье"_q;
	} else if (u == u"yo") {
		return (is(k - 1, u"l") && is(k + 1, u"n")) ? u"ьо"_q : u"ё"_q;
	} else if (u == u"yu") {
		return u"ю"_q;
	} else if (u == u"ya") {
		return u"я"_q;
	} else if (u == AP()) {
		return (is(k - 1, u"s") && is(k + 1, u"h")) ? QString() : u"ъ"_q;
	} else if (u == u"t") {
		return TsIsTse(us, k) ? u"ц"_q : u"т"_q;
	} else if (u == u"s") {
		if (is(k - 1, u"t") && TsIsTse(us, k - 1)) {
			return QString();
		} else if (is(k - 1, u"k")
			&& is(k + 1, u"i")
			&& (is(k + 2, u"ya") || (is(k + 2, u"o") && is(k + 3, u"n")))) {
			return u"ц"_q;
		} else if (is(k - 1, u"n") && is(k + 1, u"i") && is(k + 2, u"ya")) {
			return u"ц"_q;
		}
		return u"с"_q;
	}
	return L2C(u);
}

[[nodiscard]] std::optional<std::pair<int, QString>> MatchLatinDict(
		const LatinUnits &us,
		bool newSh) {
	auto word = QString();
	auto ends = std::vector<int>(us.size());
	for (auto k = 0; k != int(us.size()); ++k) {
		word.append(us[k].c);
		if (newSh && us[k].c == u"s" && UnitIs(us, k + 1, u"h")) {
			word.append(kApostrophe);
		}
		ends[k] = int(word.size());
	}
	for (auto k = int(us.size()) - 1; k >= 0; --k) {
		const auto key = word.left(ends[k]);
		const auto loanword = Dict::Latin(key);
		const auto cyrillic = loanword
			? loanword
			: newSh
			? nullptr
			: Dict::LatinShSplit(key);
		if (!cyrillic) {
			continue;
		}
		const auto rest = word.mid(ends[k]);
		const auto prefixOk = loanword && (key.size() >= kDictPrefixMin);
		if (rest.isEmpty() || prefixOk || SuffixMatches(rest)) {
			return std::make_pair(k + 1, *cyrillic);
		}
	}
	return std::nullopt;
}

void LatinWord(const QString &t, int s, int e, bool newSh, Out &out) {
	if (IsForeignLatinWord(t, s, e)) {
		for (auto k = s; k < e; ++k) {
			out.copy(k, t[k]);
		}
		return;
	}
	const auto us = SplitLatinUnits(t, s, e, newSh);
	const auto allCaps = IsAllCaps(t, s, e);
	auto from = 0;
	if (const auto dict = MatchLatinDict(us, newSh)) {
		const auto count = dict->first;
		auto stem = dict->second;
		if (count < int(us.size()) && stem.endsWith(QChar(u'ь'))) {
			stem.chop(1);
		}
		out.unit(
			us[0].start,
			us[count - 1].end,
			CaseCyrillic(stem, us[0].upper, allCaps));
		from = count;
	}
	for (auto k = from; k < int(us.size()); ++k) {
		const auto &u = us[k];
		out.unit(
			u.start,
			u.end,
			CaseCyrillic(UnitToCyrillic(us, k), u.upper, allCaps));
	}
}

[[nodiscard]] bool IsShSplitName(const QString &t, int s, int e) {
	const auto word = t.mid(s, e - s).toLower();
	for (const auto &key : Dict::LatinShSplitKeys()) {
		if (word.startsWith(key)
			&& (word.size() == key.size()
				|| SuffixMatches(word.mid(key.size())))) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] Result ToScriptChain(
		const QString &text,
		const Ranges &keep,
		LatinAlphabet alphabet) {
	auto current = text;
	auto currentKeep = keep;
	auto map = std::vector<int>(text.size() + 1);
	for (auto i = 0; i != int(map.size()); ++i) {
		map[i] = i;
	}
	const auto apply = [&](const Result &step) {
		for (auto &index : map) {
			index = step.mapIndex(index);
		}
		auto moved = Ranges();
		for (const auto &range : currentKeep) {
			const auto from = step.mapIndex(range.from);
			const auto till = step.mapIndex(range.till);
			if (till > from) {
				moved.push_back({ from, till });
			}
		}
		currentKeep = std::move(moved);
		current = step.text();
	};
	if (DetectLatinAlphabet(current, currentKeep) != alphabet) {
		apply(ToLatinAlphabet(current, alphabet, currentKeep));
	}
	apply(ToLatin(current, alphabet, currentKeep));
	return Result(text, current, std::move(map));
}

} // namespace

Result::Result(QString source, QString text, std::vector<int> map)
: _source(std::move(source))
, _text(std::move(text))
, _map(std::move(map)) {
}

const QString &Result::source() const {
	return _source;
}

const QString &Result::text() const {
	return _text;
}

bool Result::changed() const {
	return _text != _source;
}

int Result::mapIndex(int sourceIndex) const {
	return _map[std::clamp(sourceIndex, 0, int(_map.size()) - 1)];
}

int Result::sourceIndex(int resultIndex) const {
	auto lo = 0;
	auto hi = int(_map.size()) - 1;
	while (lo < hi) {
		const auto mid = (lo + hi) / 2;
		if (_map[mid] >= resultIndex) {
			hi = mid;
		} else {
			lo = mid + 1;
		}
	}
	return lo;
}

Script Detect(const QString &text, const Ranges &keep) {
	const auto mask = ProtectedMask(text, keep);
	auto latin = 0;
	auto cyrillic = 0;
	for (auto i = 0; i != text.size(); ++i) {
		if (mask[i]) {
			continue;
		} else if (IsCyrillic(text[i])) {
			++cyrillic;
		} else if (IsLatin(text[i])) {
			++latin;
		}
	}
	return (!latin && !cyrillic)
		? Script::None
		: (cyrillic >= latin)
		? Script::Cyrillic
		: Script::Latin;
}

bool IsConvertible(const QString &text, const Ranges &keep) {
	return LanguageCheck::IsConvertible(
		LanguageCheck::Count(text, ProtectedMask(text, keep)));
}

bool IsConvertibleByChoice(const QString &text, const Ranges &keep) {
	return LanguageCheck::IsConvertibleByChoice(
		LanguageCheck::Count(text, ProtectedMask(text, keep)));
}

bool IsUzbek(const QString &text, const Ranges &keep) {
	return LanguageCheck::IsUzbek(
		LanguageCheck::Count(text, ProtectedMask(text, keep)));
}

Ranges MarkdownCodeRanges(const QString &text) {
	auto result = Ranges();
	auto i = MarkdownCodeRegex().globalMatch(text);
	while (i.hasNext()) {
		const auto m = i.next();
		result.push_back({
			int(m.capturedStart()),
			int(m.capturedEnd()),
		});
	}
	return result;
}

LatinAlphabet DetectLatinAlphabet(const QString &text, const Ranges &keep) {
	return LatinAlphabetOf(text, ProtectedMask(text, keep));
}

Result ToLatin(
		const QString &text,
		LatinAlphabet alphabet,
		const Ranges &keep) {
	const auto n = int(text.size());
	const auto mask = ProtectedMask(text, keep);
	auto out = Out(n);
	auto i = 0;
	while (i < n) {
		if (mask[i] || !IsCyrillic(text[i])) {
			out.copy(i, text[i]);
			++i;
			continue;
		}
		auto j = i + 1;
		while (j < n && !mask[j] && IsCyrillic(text[j])) {
			++j;
		}
		CyrillicWord(text, i, j, (alphabet == LatinAlphabet::New), out);
		i = j;
	}
	return out.finish(text);
}

Result ToCyrillic(
		const QString &text,
		const Ranges &keep,
		std::optional<LatinAlphabet> alphabet) {
	const auto n = int(text.size());
	const auto mask = ProtectedMask(text, keep);
	const auto newSh = (alphabet
		? *alphabet
		: LatinAlphabetOf(text, mask)) == LatinAlphabet::New;
	auto out = Out(n);
	auto i = 0;
	while (i < n) {
		if (mask[i] || !IsLatin(text[i])) {
			out.copy(i, text[i]);
			++i;
			continue;
		}
		const auto j = LatinWordEnd(text, i, mask);
		LatinWord(text, i, j, newSh, out);
		i = j;
	}
	return out.finish(text);
}

Result ToLatinAlphabet(
		const QString &text,
		LatinAlphabet target,
		const Ranges &keep) {
	const auto n = int(text.size());
	const auto mask = ProtectedMask(text, keep);
	const auto toNew = (target == LatinAlphabet::New);
	auto out = Out(n);
	auto i = 0;
	while (i < n) {
		if (mask[i] || !IsLatin(text[i])) {
			out.copy(i, text[i]);
			++i;
			continue;
		}
		const auto j = LatinWordEnd(text, i, mask);
		if (IsForeignLatinWord(text, i, j)) {
			for (auto k = i; k < j; ++k) {
				out.copy(k, text[k]);
			}
			i = j;
			continue;
		}
		const auto newSh = !toNew || IsShSplitName(text, i, j);
		const auto us = SplitLatinUnits(text, i, j, newSh);
		const auto allCaps = IsAllCaps(text, i, j);
		const auto count = int(us.size());
		for (auto k = 0; k != count; ++k) {
			const auto &u = us[k];
			const auto original = text.mid(u.start, u.end - u.start);
			const auto is = [&](int index, QStringView value) {
				return UnitIs(us, index, value);
			};
			auto mapped = std::optional<QString>();
			if (toNew) {
				if (u.c == u"sh") {
					mapped = u"ş"_q;
				} else if (u.c == u"ch") {
					mapped = u"ç"_q;
				} else if (u.c == OU()) {
					mapped = u"ö"_q;
				} else if (u.c == GU()) {
					mapped = u"ğ"_q;
				} else if (u.c == AP() && is(k - 1, u"s") && is(k + 1, u"h")) {
					mapped = QString();
				}
			} else if (original.size() == 1) {
				if (u.c == u"sh" || u.c == u"ch" || u.c == OU() || u.c == GU()) {
					mapped = u.c;
				} else if (u.c == u"s" && is(k + 1, u"h")) {
					mapped = u"s"_q + kApostrophe;
				}
			}
			if (!mapped) {
				out.unit(u.start, u.end, original);
			} else {
				const auto fullUpper = allCaps
					|| (k + 1 < count && us[k + 1].upper)
					|| (k + 1 == count && k > 0 && us[k - 1].upper);
				out.unit(
					u.start,
					u.end,
					CaseLatin(*mapped, u.upper, fullUpper));
			}
		}
		i = j;
	}
	return out.finish(text);
}

Result ToScript(const QString &text, Target target, const Ranges &keep) {
	switch (target) {
	case Target::Cyrillic: return ToCyrillic(text, keep);
	case Target::Latin:
		return ToScriptChain(text, keep, LatinAlphabet::Current);
	case Target::NewLatin:
		return ToScriptChain(text, keep, LatinAlphabet::New);
	}
	Unexpected("Target in UzTranslit::ToScript.");
}

} // namespace Fenix::UzTranslit
