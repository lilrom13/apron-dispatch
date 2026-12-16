#pragma once

#include "domain/AviationCalc.h"
#include "domain/Models.h"
#include <QTextDocument>
#include <QTextFormat>
#include <memory>

class QPrinter;

namespace apron {

constexpr int kSectionHeading = QTextFormat::UserProperty + 1; // set on the tables that are section headings

/**
 * Pure C++ / Qt QTextCursor + QTextTable document builder for printing
 * and PDF export of mission briefings. Zero HTML strings.
 */
std::unique_ptr<QTextDocument> createBriefingDocument(
    const Mission& mission,
    const MissionInputs& inputs,
    const MissionMetrics& metrics,
    bool rawTeletypeMode = false
);

/**
 * Lays the document out on pages of this size. A section heading at the bottom of a page moves to the next page
 * when the first line of its section is there.
 */
void paginateBriefing(QTextDocument& document, const QSizeF& pageSize);

// Prints on A4 with the mission code and the page number at the bottom of every page.
void printBriefing(const QTextDocument& document, const QString& missionCode, QPrinter& printer);

} // namespace apron
