// Crashes the real program in every way it can happen, and reads what it leaves behind (Windows only).
#include "services/CrashReport.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

using namespace apron;

class CrashTest : public QObject {
    Q_OBJECT

private:
    static QString contentOf(const QString& path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString{};
    }

private slots:
    void everyCrashLeavesAReport_data() {
        QTest::addColumn<QString>("reason");
        QTest::newRow("memory") << "bad memory access (0xC0000005), writing 0x0000000000000010";
        QTest::newRow("stack") << "stack overflow";
        QTest::newRow("exception") << "Reason: test of the crash report";
        QTest::newRow("fatal") << "Reason: test of the crash report";
    }

    void everyCrashLeavesAReport() {
#ifndef Q_OS_WIN
        QSKIP("Crash reports are made on Windows only");
#endif
        QFETCH(QString, reason);
        QTemporaryDir dir;
        QProcess program;
        program.start(APRON_PROGRAM, {"--data-file", dir.filePath("data.json"), "--crash-test", QTest::currentDataTag()});
        QVERIFY(program.waitForFinished(60000));
        QVERIFY(program.exitCode() != 0);

        const QString logs = dir.filePath("logs");
        QCOMPARE(QDir(logs).entryList({"crash-*.new"}).size(), 1);
        const QString report = takeCrashReport(logs, logs + "/apron-dispatch.log");
        QVERIFY(report.endsWith(".txt"));
        const QString text = contentOf(report);
        QVERIFY2(text.contains(reason), qPrintable(text));
        QVERIFY(text.contains("Apron Dispatch "));
        QVERIFY2(text.count("ApronDispatch.exe + 0x") >= 2, qPrintable(text));
        QVERIFY(text.contains("INFO  START ")); // the log
        QVERIFY(!text.contains(QDir::homePath(), Qt::CaseInsensitive));
        QVERIFY(takeCrashReport(logs, logs + "/apron-dispatch.log").isEmpty()); // shown once
    }

    void oldReportsAreCleanedUp() {
        QTemporaryDir dir;
        for (int i = 10; i < 25; ++i) {
            QFile f(dir.filePath(QString("crash-202612%1-120000.txt").arg(i)));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        QVERIFY(takeCrashReport(dir.path(), dir.filePath("none.log")).isEmpty());
        const QStringList left = QDir(dir.path()).entryList({"crash-*"}, QDir::Files, QDir::Name);
        QCOMPARE(left.size(), 10);
        QCOMPARE(left.first(), QString("crash-20261215-120000.txt"));
    }

    void logInTheReportHasNoUserFolder() {
        QTemporaryDir dir;
        QFile log(dir.filePath("a.log"));
        QVERIFY(log.open(QIODevice::WriteOnly));
        for (int i = 0; i < 500; ++i) log.write("line " + QByteArray::number(i) + "\n");
        log.write("OPENED " + (QDir::homePath() + "/plans/a.lnmpln\n").toUtf8());
        log.write("OPENED " + (QDir::toNativeSeparators(QDir::homePath() + "/plans/b.lnmpln") + "\n").toUtf8());
        log.close();
        QFile crash(dir.filePath("crash-20261216-120000.new"));
        QVERIFY(crash.open(QIODevice::WriteOnly));
        crash.close();
        const QString text = contentOf(takeCrashReport(dir.path(), log.fileName()));
        QVERIFY(text.contains("OPENED ~/plans/a.lnmpln"));
        QVERIFY(text.contains("b.lnmpln"));
        QVERIFY(text.contains("line 499"));
        QVERIFY(!text.contains("line 400"));
        QVERIFY(!text.contains(QDir::homePath()) && !text.contains(QDir::toNativeSeparators(QDir::homePath())));
    }
};

QTEST_GUILESS_MAIN(CrashTest)
#include "tst_crash.moc"
