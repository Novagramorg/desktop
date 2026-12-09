/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/translit/uz_language_check.h"

namespace Fenix::UzTranslit::LanguageCheck {
namespace {

constexpr auto kTutuq = char16_t(0x02BC);
constexpr auto kApostrophes = std::u16string_view(u"'`ʻʼ‘’");
constexpr auto kOtherLetters = std::u16string_view(u"әіңөүұһӣӯҷıüəä");

[[nodiscard]] bool Contains(std::u16string_view list, char16_t c) {
	return list.find(c) != std::u16string_view::npos;
}

[[nodiscard]] bool IsApostrophe(char16_t c) {
	return Contains(kApostrophes, c);
}

[[nodiscard]] bool IsCyrillicCode(char16_t c) {
	return (c >= 0x0400) && (c <= 0x04FF);
}

[[nodiscard]] QSet<QString> WordSet(const QString &words) {
	auto result = QSet<QString>();
	for (auto word : words.simplified().split(QChar(' '), Qt::SkipEmptyParts)) {
		result.insert(word.replace(QChar('\''), QChar(kTutuq)));
	}
	return result;
}

[[nodiscard]] const QSet<QString> &UzbekWords() {
	static const auto result = WordSet(uR"(
va bu shu u men sen siz biz ular bilan uchun uçun emas ham yo'q yöq bor edi
ekan kerak qanday nima juda endi keyin lekin ammo yaxshi yaxşi rahmat salom
assalomu alaykum orqali kabi faqat hamma barcha bo'lsa bölsa bo'ladi böladi
qildi deb dedi haqida yana hozir bugun ertaga kecha iltimos xop mayli ha nega
qayerda qachon chunki çunki agar shunday şunday hech qiling bo'ldi böldi kim
qaysi necha
ва бу шу у мен сен сиз биз улар билан учун эмас ҳам йўқ бор эди экан керак
қандай нима жуда энди кейин лекин аммо яхши раҳмат салом ассалому алайкум
орқали каби фақат ҳамма барча бўлса бўлади қилди деб деди ҳақида яна ҳозир
бугун эртага кеча илтимос хоп майли ҳа нега қаерда қачон чунки агар шундай ҳеч
қилинг бўлди ким қайси неча
)"_q);
	return result;
}

[[nodiscard]] const QSet<QString> &RussianWords() {
	static const auto result = WordSet(uR"(
и в не на что как это привет спасибо я ты он она мы вы они с по для но да нет
все всё так уже еще ещё когда где тоже только был была были есть меня тебя его
её ее хорошо будет можно надо очень сейчас здесь там кто почему потому если или
от до за из к же бы ли тогда всегда никогда туда сюда куда года мне тебе вам нам
их пока давай ладно спокойной ночи утро доброе добрый день вечер
)"_q);
	return result;
}

[[nodiscard]] const QSet<QString> &EnglishWords() {
	static const auto result = WordSet(uR"(
the and is are was were you to of in it for on with this that hello hi ok okay
thanks thank please yes what how have has be i my we your will can not but do
did so if at from good me he she they our just about there here when where who
why see go get got know open shop shopping check chat share push fresh show she
should much such which each teach church rich change choose cash wash wish fish
finish flash crash short ship shirt shoe shut sharp shape shot touch watch match
catch lunch launch search reach coach beach chip cheap chief chair chance
english shower dish bush rush brush hash smash cheers cheese chicken chill
check-in checkout
)"_q);
	return result;
}

constexpr std::u16string_view kUzbekLatinSuffixes[] = {
	u"larni", u"lar", u"ning", u"dagi", u"dan", u"ga", u"da", u"ni", u"gan",
	u"moqda", u"yapti", u"miz", u"dir",
};

constexpr std::u16string_view kUzbekCyrillicSuffixes[] = {
	u"ларни", u"лар", u"нинг", u"даги", u"дан", u"га", u"да", u"ни", u"ган",
	u"моқда", u"япти", u"миз", u"дир",
};

constexpr std::u16string_view kRussianEndings[] = {
	u"ться", u"тся", u"ого", u"его", u"ая", u"ое", u"ий", u"ть",
};

[[nodiscard]] bool HasSuffix(
		const QString &word,
		std::u16string_view suffix,
		int minimumStem) {
	return (word.size() >= int(suffix.size()) + minimumStem)
		&& word.endsWith(QStringView(suffix.data(), qsizetype(suffix.size())));
}

template <size_t Size>
[[nodiscard]] bool HasAnySuffix(
		const QString &word,
		const std::u16string_view (&suffixes)[Size],
		int minimumStem) {
	for (const auto suffix : suffixes) {
		if (HasSuffix(word, suffix, minimumStem)) {
			return true;
		}
	}
	return false;
}

void Score(const QString &raw, Counts &counts) {
	auto start = 0;
	auto end = int(raw.size());
	while (start < end && raw[start].unicode() == kTutuq) {
		++start;
	}
	const auto finalMark = [&] {
		if (end - start < 2) {
			return false;
		}
		const auto before = raw[end - 2].unicode();
		return (before == u'o') || (before == u'g');
	};
	while (end > start
		&& raw[end - 1].unicode() == kTutuq
		&& !finalMark()) {
		--end;
	}
	if (start >= end) {
		return;
	}
	const auto word = raw.mid(start, end - start);

	auto cyrillic = false;
	auto uzbekLetter = false;
	auto russianLetter = false;
	auto otherLetter = false;
	auto englishLetter = false;
	auto previous = char16_t(0);
	for (auto index = 0; index != word.size(); ++index) {
		const auto c = word[index].unicode();
		if (IsCyrillicCode(c)) {
			cyrillic = true;
		}
		if (c == u'ў' || c == u'қ' || c == u'ғ' || c == u'ҳ') {
			uzbekLetter = true;
		} else if (c == u'ö' || c == u'ğ' || c == u'ş' || c == u'ç') {
			uzbekLetter = true;
		} else if (c == kTutuq && (previous == u'o' || previous == u'g')) {
			if (index + 1 < word.size()) {
				uzbekLetter = true;
			}
		} else if (c == u'ы' || c == u'щ') {
			russianLetter = true;
		} else if (Contains(kOtherLetters, c)) {
			otherLetter = true;
		} else if (c == u'w') {
			englishLetter = true;
		} else if (c == u'h' && previous == u't') {
			englishLetter = true;
		} else if (previous == u'c' && c != u'h') {
			englishLetter = true;
		}
		previous = c;
	}
	if (previous == u'c') {
		englishLetter = true;
	}

	if (otherLetter) {
		counts.other += 3;
	} else if (uzbekLetter) {
		counts.uzbek += 3;
	}
	if (russianLetter) {
		counts.russian += 3;
	}
	if (englishLetter) {
		counts.english += 1;
	}
	if (word.size() <= 9) {
		if (UzbekWords().contains(word)) {
			counts.uzbek += 2;
		}
		if (RussianWords().contains(word)) {
			counts.russian += 2;
		}
		if (EnglishWords().contains(word)) {
			counts.english += 2;
		}
	}
	if (cyrillic) {
		if (HasAnySuffix(word, kUzbekCyrillicSuffixes, 3)) {
			counts.uzbek += 1;
		}
		if (HasAnySuffix(word, kRussianEndings, 2)
			|| HasSuffix(word, u"ой", 4)) {
			counts.russian += 1;
		}
	} else if (HasAnySuffix(word, kUzbekLatinSuffixes, 3)) {
		counts.uzbek += 1;
	}
}

} // namespace

Counts Count(const QString &text, const std::vector<char> &mask) {
	auto counts = Counts();
	auto word = QString();
	word.reserve(32);
	const auto n = int(text.size());
	for (auto i = 0; i <= n; ++i) {
		if (i < n && !mask[i]) {
			const auto ch = text[i];
			const auto apostrophe = IsApostrophe(ch.unicode());
			if (apostrophe || ch.isLetter()) {
				const auto c = apostrophe ? kTutuq : ch.toLower().unicode();
				word.append(QChar(c));
				if (IsCyrillicCode(c)) {
					++counts.cyrillicLetters;
				} else if ((c >= u'a' && c <= u'z')
					|| c == u'ö'
					|| c == u'ğ'
					|| c == u'ş'
					|| c == u'ç') {
					++counts.latinLetters;
				}
				continue;
			}
		}
		if (!word.isEmpty()) {
			Score(word, counts);
			word.clear();
		}
	}
	return counts;
}

bool IsUzbek(const Counts &counts) {
	return (counts.uzbek >= 2) && (counts.uzbek > counts.foreign());
}

bool IsConvertible(const Counts &counts) {
	if (IsUzbek(counts)) {
		return true;
	} else if (!counts.cyrillicLetters && !counts.latinLetters) {
		return false;
	} else if (counts.cyrillicLetters > counts.latinLetters) {
		return !counts.other
			&& (counts.uzbek > 0)
			&& (counts.russian < counts.uzbek);
	}
	return !counts.foreign();
}

bool IsConvertibleByChoice(const Counts &counts) {
	if (IsUzbek(counts)) {
		return true;
	} else if (!counts.cyrillicLetters && !counts.latinLetters) {
		return false;
	} else if (counts.cyrillicLetters > counts.latinLetters) {
		return !counts.other
			&& (!counts.russian || (counts.russian < counts.uzbek));
	}
	return !counts.foreign();
}

} // namespace Fenix::UzTranslit::LanguageCheck
