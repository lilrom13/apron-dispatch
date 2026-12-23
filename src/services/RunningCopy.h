#pragma once

#include <QObject>
#include <QString>

class QLocalServer;

namespace apron {

// The program started a second time with the same data file: it hands its file to the copy that runs, which comes to the
// front. Only on this computer and only between programs of the same user.
class RunningCopy : public QObject {
    Q_OBJECT
public:
    explicit RunningCopy(const QString& dataPath, QObject* parent = nullptr);

    // To the copy that runs; an empty file only brings it to the front. False when there is none.
    bool handOver(const QString& file) const;
    bool listen(); // as the copy that runs

signals:
    void opened(const QString& file); // empty: only come to the front

private:
    void onConnection();

    QString m_name;
    QLocalServer* m_server = nullptr;
};

} // namespace apron
