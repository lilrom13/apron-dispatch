#pragma once
#include <QLocale>
#include <QString>

namespace apron {

// The language of the program's own texts. Data files, codes and what comes from other programs stay as they are.
enum class Language { English, French };

Language language();
void setLanguage(Language language); // at the start of the program, before any text is made

QString languageCode(Language language);                // "en", "fr"
Language languageFromCode(const QString& code);         // English for all that is not known
Language languageFor(const QLocale& system);            // French for a French system, English for all others
QString languageName(Language language);                // in the language itself

// The text in the chosen language, or as it is when resources/lang/fr.json does not have it.
// The context tells two meanings of one English text apart: tl("Trip", "journey") is "Trip @journey" there.
QString tl(const char* english, const char* context = nullptr);
QString tl(const QString& english, const char* context = nullptr);

QLocale textLocale(); // for the names of months and days, and for numbers in sentences

} // namespace apron
