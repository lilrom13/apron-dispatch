// The French texts: every text of the program has one, they fit, and the data files do not depend on the language.
#include "app/DispatchController.h"
#include "app/WeatherWebServer.h"
#include "domain/Checklist.h"
#include "domain/Language.h"
#include "domain/MissionStatus.h"
#include "domain/PerformanceTables.h"
#include "services/JsonDataStore.h"
#include "services/PluginLinkServer.h"

#include <QDirIterator>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace apron;

class LanguageTest : public QObject {
    Q_OBJECT

    static QJsonObject texts(const QString& path) {
        QFile f(QStringLiteral(APRON_SOURCE_DIR) + path);
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }

    // The marks for values: %1 %2 of the program, {1} of the iPad page
    static QStringList marks(const QString& text) {
        static const QRegularExpression mark("%L?[1-9]|\\{[0-9A-Za-z]+\\}");
        QStringList out;
        for (auto it = mark.globalMatch(text); it.hasNext();) out << it.next().captured();
        out.sort();
        out.removeDuplicates();
        return out;
    }

    static QString unescaped(QString text) {
        static const QRegularExpression code("\\\\u([0-9A-Fa-f]{4})");
        for (auto m = code.match(text); m.hasMatch(); m = code.match(text)) text.replace(m.captured(), QChar(m.captured(1).toUShort(nullptr, 16)));
        return text.replace("\\n", "\n").replace("\\\"", "\"").replace("\\\\", "\\");
    }

private slots:
    void cleanup() { setLanguage(Language::English); }

    void systemLanguageChoosesTheFirstOne() {
        QVERIFY(languageFor(QLocale("fr_FR")) == Language::French);
        QVERIFY(languageFor(QLocale("fr_CA")) == Language::French);
        for (const char* other : {"en_GB", "en_US", "es_ES", "de_DE", "ja_JP", "C"}) QVERIFY(languageFor(QLocale(other)) == Language::English);
        QVERIFY(languageFromCode("fr") == Language::French);
        for (const char* other : {"en", "", "es", "FRENCH"}) QVERIFY(languageFromCode(other) == Language::English);
        for (const Language l : {Language::English, Language::French}) QVERIFY(languageFromCode(languageCode(l)) == l);
    }

    void frenchTextsHaveTheSameValuesAsTheEnglishOnes() {
        for (const QString path : {"/resources/lang/fr.json", "/src/web/fr.json"}) {
            const QJsonObject all = texts(path);
            QVERIFY2(all.size() > 100, qPrintable(path));
            for (auto it = all.begin(); it != all.end(); ++it) {
                const QString french = it.value().toString();
                QVERIFY2(!french.isEmpty(), qPrintable(it.key()));
                QVERIFY2(marks(it.key()) == marks(french), qPrintable(it.key() + " => " + french));
            }
        }
    }

    void everyTextOfTheProgramIsInTheList() {
        const QJsonObject all = texts("/resources/lang/fr.json");
        static const QRegularExpression call("\\btl\\(\\s*((?:\"(?:[^\"\\\\]|\\\\.)*\"\\s*)+)(?:,\\s*\"([^\"]*)\"\\s*)?\\)");
        static const QRegularExpression part("\"((?:[^\"\\\\]|\\\\.)*)\"");
        QStringList missing;
        int found = 0;
        QDirIterator files(QStringLiteral(APRON_SOURCE_DIR) + "/src", {"*.cpp", "*.h"}, QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            QFile f(files.next());
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QString code = QString::fromUtf8(f.readAll());
            for (auto it = call.globalMatch(code); it.hasNext();) {
                const auto m = it.next();
                QString text;
                for (auto p = part.globalMatch(m.captured(1)); p.hasNext();) text += p.next().captured(1);
                text = unescaped(text);
                ++found;
                if (!all.contains(text) && !all.contains(text + " @" + m.captured(2))) missing << QFileInfo(f).fileName() + ": " + text;
            }
        }
        QVERIFY(found > 2500);
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join("\n")));
    }

    void dataFileIsTheSameInBothLanguages() {
        QTemporaryDir dir;
        const auto written = [&](Language language, const QString& name) {
            setLanguage(language);
            const QString path = dir.filePath(name);
            JsonDataStore store(path);
            Mission m = store.data().missions.first();
            m.status = MissionStatus::Released;
            store.saveMission(m);
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
        };
        const QJsonObject english = written(Language::English, "en.json"), french = written(Language::French, "fr.json");
        QVERIFY(!english["missions"].toArray().isEmpty());
        for (const char* list : {"missions", "aircraft", "airports", "crew"}) {
            const QJsonArray a = english[QLatin1String(list)].toArray(), b = french[QLatin1String(list)].toArray();
            QCOMPARE(a.size(), b.size());
            for (qsizetype i = 0; i < a.size(); ++i) {
                QJsonObject x = a[i].toObject(), y = b[i].toObject();
                for (const char* time : {"createdAt", "updatedAt"}) { x.remove(QLatin1String(time)); y.remove(QLatin1String(time)); }
                QCOMPARE(QJsonDocument(x).toJson(), QJsonDocument(y).toJson());
            }
        }
        setLanguage(Language::French);
        QCOMPARE(toString(MissionStatus::Released), QString("Released")); // kept in files
        QVERIFY(statusText(MissionStatus::Released) != "Released");       // shown
    }

    void signedAircraftFileDoesNotDependOnTheLanguage() {
        PerformanceTables tables;
        tables.name = "Example";
        tables.revision = "2";
        tables.burnCorrectionPct = 5;
        const QString english = tables.identity();
        QCOMPARE(shownAircraftFile(english), english);
        setLanguage(Language::French);
        QCOMPARE(tables.identity(), english); // else a signed mission would ask for a new signature
        QVERIFY(shownAircraftFile(english) != english);
    }

    void checklistsHaveTheSameLinesInBothLanguages() {
        const QStringList english = standardChecklists().split('\n');
        setLanguage(Language::French);
        const QStringList french = standardChecklists().split('\n');
        QCOMPARE(french.size(), english.size());
        for (qsizetype i = 0; i < english.size(); ++i) {
            QCOMPARE(marks(french[i]), marks(english[i]));
            QCOMPARE(french[i].startsWith('#'), english[i].startsWith('#'));
        }
    }

    void cockpitGetsPlainLettersAndAnEnglishSentenceToSay() {
        WatchAlert a;
        a.id = "storm-1";
        a.kind = WatchHazardKind::Storm;
        a.title = QString::fromUtf8("Orage « sévère » à l’arrivée, œil dégagé");
        const auto sent = [&] { return QJsonDocument::fromJson(PluginLinkServer::encodeAlert(a, false)).object(); };
        QVERIFY(sent()["spoken"].toString().isEmpty()); // the title itself is English then
        setLanguage(Language::French);
        QCOMPARE(sent()["title"].toString(), QString("Orage \" severe \" a l'arrivee, oeil degage"));
        QCOMPARE(sent()["spoken"].toString(), QString("Storm ahead"));
    }

    void ipadPageGetsItsTexts() {
        QTemporaryDir dir;
        DispatchController controller(std::make_unique<JsonDataStore>(dir.filePath("data.json")));
        WeatherWebServer server(&controller);
        QVERIFY(server.start(QHostAddress::LocalHost, 0));
        const auto page = [&] {
            QNetworkAccessManager nam;
            QNetworkReply* r = nam.get(QNetworkRequest(QUrl(QString("http://127.0.0.1:%1/texts.js").arg(server.port()))));
            QSignalSpy done(r, &QNetworkReply::finished);
            if (!r->isFinished()) done.wait(15000);
            return QString::fromUtf8(r->readAll());
        };
        QVERIFY(page().contains("LANGUAGE = 'en'") && page().contains("TEXTS = {}"));
        setLanguage(Language::French);
        QVERIFY(page().contains("LANGUAGE = 'fr'") && page().contains("Carburant"));
    }

    void everyTextOfTheIpadPageIsInItsList() {
        const QJsonObject all = texts("/src/web/fr.json");
        QFile f(QStringLiteral(APRON_SOURCE_DIR) + "/src/web/app.js");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString code = QString::fromUtf8(f.readAll());
        static const QRegularExpression call("\\btl\\(\\s*'((?:[^'\\\\]|\\\\.)*)'");
        QStringList missing;
        int found = 0;
        for (auto it = call.globalMatch(code); it.hasNext(); ++found) {
            const QString text = it.next().captured(1).replace("\\'", "'");
            if (!all.contains(text)) missing << text;
        }
        QVERIFY(found > 50);
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join("\n")));
    }
};

QTEST_GUILESS_MAIN(LanguageTest)
#include "tst_language.moc"
