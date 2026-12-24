#include "UpdateChecker.h"
#include "domain/AppInfo.h"
#include "domain/Language.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QVersionNumber>

namespace apron {

namespace {
struct Version {
    QVersionNumber number;
    QString suffix; // "beta.1", empty for the final version
};

Version parseVersion(QString text) {
    text = text.trimmed();
    if (text.startsWith('v', Qt::CaseInsensitive)) text.remove(0, 1);
    qsizetype end = 0;
    Version v;
    v.number = QVersionNumber::fromString(text, &end);
    v.suffix = text.mid(end);
    if (v.suffix.startsWith('-')) v.suffix.remove(0, 1);
    return v;
}
} // namespace

bool isNewerVersion(const QString& version, const QString& than) {
    const Version a = parseVersion(version), b = parseVersion(than);
    if (a.number.isNull() || b.number.isNull()) return false;
    if (const int order = QVersionNumber::compare(a.number, b.number); order != 0) return order > 0;
    if (a.suffix.isEmpty() || b.suffix.isEmpty()) return a.suffix.isEmpty() && !b.suffix.isEmpty();
    // "beta.10" after "beta.9", and "rc.1" after both
    const QVersionNumber na = QVersionNumber::fromString(a.suffix.section('.', 1)), nb = QVersionNumber::fromString(b.suffix.section('.', 1));
    const int kind = QString::compare(a.suffix.section('.', 0, 0), b.suffix.section('.', 0, 0), Qt::CaseInsensitive);
    return kind != 0 ? kind > 0 : QVersionNumber::compare(na, nb) > 0;
}

std::optional<ReleaseInfo> newerRelease(const QByteArray& gitHubReleases, const QString& running, QString* error) {
    const QJsonDocument doc = QJsonDocument::fromJson(gitHubReleases);
    if (!doc.isArray()) {
        if (error) *error = tl("The answer of GitHub cannot be read.");
        return std::nullopt;
    }
    std::optional<ReleaseInfo> newest, newestFinal;
    for (const QJsonValue& value : doc.array()) {
        const QJsonObject o = value.toObject();
        if (o["draft"].toBool()) continue;
        QString tag = o["tag_name"].toString().trimmed();
        if (tag.startsWith('v')) tag.remove(0, 1);
        const ReleaseInfo r{parseVersion(tag).number.isNull() ? QString() : tag, o["name"].toString(), QUrl(o["html_url"].toString())};
        if (r.version.isEmpty() || r.page.scheme() != "https" || r.page.host() != "github.com") continue; // it is opened in the browser
        if (!newest || isNewerVersion(r.version, newest->version)) newest = r;
        if (!o["prerelease"].toBool() && (!newestFinal || isNewerVersion(r.version, newestFinal->version))) newestFinal = r;
    }
    const bool betaTester = !parseVersion(running).suffix.isEmpty();
    const auto& candidate = betaTester || !newestFinal ? newest : newestFinal;
    return candidate && isNewerVersion(candidate->version, running) ? candidate : std::nullopt;
}

UpdateChecker::UpdateChecker(QObject* parent) : QObject(parent), m_network(new QNetworkAccessManager(this)) {}

void UpdateChecker::check(const QString& running) {
    if (m_reply) return; // the answer is on its way
    QNetworkRequest request(QUrl("https://api.github.com/repos/lilrom13/apron-dispatch/releases?per_page=30"));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("User-Agent", kUserAgent);
    request.setTransferTimeout(15000);
    QNetworkReply* reply = m_network->get(request);
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, running]() {
        reply->deleteLater();
        m_reply = nullptr;
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(reply->errorString());
            return;
        }
        QString error;
        const auto newer = newerRelease(reply->readAll(), running, &error);
        if (!error.isEmpty()) emit failed(error);
        else emit finished(newer);
    });
}

} // namespace apron
