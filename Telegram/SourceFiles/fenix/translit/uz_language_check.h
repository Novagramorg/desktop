/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

namespace Fenix::UzTranslit::LanguageCheck {

struct Counts {
	int cyrillicLetters = 0;
	int latinLetters = 0;
	int uzbek = 0;
	int russian = 0;
	int english = 0;
	int other = 0;

	[[nodiscard]] int foreign() const {
		return russian + english + other;
	}
};

[[nodiscard]] Counts Count(const QString &text, const std::vector<char> &mask);

[[nodiscard]] bool IsUzbek(const Counts &counts);
[[nodiscard]] bool IsConvertible(const Counts &counts);
[[nodiscard]] bool IsConvertibleByChoice(const Counts &counts);

} // namespace Fenix::UzTranslit::LanguageCheck
