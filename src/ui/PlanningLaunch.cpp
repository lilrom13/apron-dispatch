#include "PlanningLaunch.h"
#include "app/DispatchController.h"
#include "domain/LittleNavmapLink.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>

namespace apron {

void openInSimBrief(QWidget* parent, const QUrl& url, const QString& error) {
    if (url.isEmpty()) {
        QMessageBox::information(parent, "Plan in SimBrief", error);
        return;
    }
    if (!QDesktopServices::openUrl(url)) {
        QMessageBox::warning(parent, "Plan in SimBrief", "The browser could not be opened. The address is:\n\n" + url.toString());
    }
}

bool openInLittleNavmap(QWidget* parent, DispatchController* controller, const QString& route, const QString& error) {
    if (route.isEmpty()) {
        QMessageBox::information(parent, "Plan in Little Navmap", error);
        return false;
    }
    QString exe = controller->littleNavmapPath();
    if (exe.isEmpty()) {
        exe = QFileDialog::getOpenFileName(parent, "Where is Little Navmap? (littlenavmap.exe)", QString(),
                                           "Little Navmap (littlenavmap.exe littlenavmap);;All Files (*)");
        if (exe.isEmpty()) return false;
        DispatchSettings settings = controller->data().settings;
        settings.littleNavmapPath = QDir::toNativeSeparators(exe);
        controller->saveSettings(controller->data().defaultCaptain, settings);
    }
    if (!QProcess::startDetached(exe, littleNavmapArguments(route), QFileInfo(exe).absolutePath())) {
        QMessageBox::warning(parent, "Plan in Little Navmap", QString("Little Navmap could not be started:\n%1").arg(exe));
        return false;
    }
    return true;
}

QString askSimBriefPilot(QWidget* parent, DispatchController* controller) {
    const QString pilot = controller->defaultSimBriefPilot();
    if (!pilot.isEmpty()) return pilot;
    bool ok = false;
    const QString typed = QInputDialog::getText(parent, "SimBrief",
                                                "SimBrief Pilot ID or user name.\nAdd it to the crew list (Airline...) to skip this question.",
                                                QLineEdit::Normal, QString(), &ok).trimmed();
    return ok ? typed : QString();
}

} // namespace apron
