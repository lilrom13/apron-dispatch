#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;

namespace apron {

struct ReleaseInfo {
    QString version; // "0.3.0-beta.1"
    QString name;
    QUrl page;
};

// "0.3.0-beta.2" is newer than "0.3.0-beta.1", and "0.3.0" newer than both. False when one of them is no version.
bool isNewerVersion(const QString& version, const QString& than);

// The newest release in GitHub's list that is newer than the running version. A beta counts only for somebody who runs a
// beta, or while there are only betas.
std::optional<ReleaseInfo> newerRelease(const QByteArray& gitHubReleases, const QString& running, QString* error = nullptr);

// Asks GitHub for the published versions. Nothing is sent but the request itself, and nothing is downloaded or installed.
class UpdateChecker : public QObject {
    Q_OBJECT
public:
    explicit UpdateChecker(QObject* parent = nullptr);
    void check(const QString& running);

signals:
    void finished(const std::optional<apron::ReleaseInfo>& newer);
    void failed(const QString& error);

private:
    QNetworkAccessManager* m_network;
    QPointer<QNetworkReply> m_reply;
};

} // namespace apron
