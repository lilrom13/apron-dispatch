#include "Language.h"

#include <QDebug>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>

// Outside the namespace, as Q_INIT_RESOURCE requires. The texts are part of a static library.
static void initLanguageResources() { Q_INIT_RESOURCE(lang); }

namespace apron {

namespace {

Language g_language = Language::English;

const QHash<QString, QString>& frenchTexts() {
    static const QHash<QString, QString> texts = [] {
        initLanguageResources();
        QHash<QString, QString> out;
        QFile file(":/lang/fr.json");
        if (!file.open(QIODevice::ReadOnly)) {
            qWarning("The French texts are missing.");
            return out;
        }
        const QJsonObject all = QJsonDocument::fromJson(file.readAll()).object();
        out.reserve(all.size());
        for (auto it = all.begin(); it != all.end(); ++it) out.insert(it.key(), it.value().toString());
        return out;
    }();
    return texts;
}

} // namespace

Language language() { return g_language; }

void setLanguage(Language language) {
    if (language == Language::French) frenchTexts(); // read once here, so that other threads only look texts up
    g_language = language;
}

QString languageCode(Language language) { return language == Language::French ? "fr" : "en"; }

Language languageFromCode(const QString& code) { return code == "fr" ? Language::French : Language::English; }

Language languageFor(const QLocale& system) { return system.language() == QLocale::French ? Language::French : Language::English; }

QString languageName(Language language) { return language == Language::French ? QStringLiteral("Français") : QStringLiteral("English"); }

QString tl(const char* english, const char* context) { return tl(QString::fromUtf8(english), context); }

QString tl(const QString& english, const char* context) {
    if (g_language == Language::English || english.isEmpty()) return english;
    const auto& texts = frenchTexts();
    if (context) {
        if (const auto it = texts.constFind(english + " @" + QLatin1String(context)); it != texts.cend()) return *it;
    }
    return texts.value(english, english);
}

QLocale textLocale() {
    return g_language == Language::French ? QLocale(QLocale::French, QLocale::France) : QLocale(QLocale::English, QLocale::UnitedStates);
}

} // namespace apron
