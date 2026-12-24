#include "RandomPassenger.h"
#include "Language.h"

#include <QRandomGenerator>

namespace apron {

Passenger randomPassenger(const QList<Passenger>& already, QRandomGenerator& random) {
    static const QStringList kFirstNames = {
        "Claire", "Julien", "Elena", "Marcus", "Henri", "Sophie", "Lukas", "Camille",
        "Matteo", "Amelie", "Henrik", "Katarina", "Olivier", "Beatrice", "Sebastian", "Isabelle",
        "Antoine", "Charlotte", "Jonas", "Margaux", "Thomas", "Chiara", "Daniel", "Pauline",
        "Soren", "Nadia", "Victor", "Hannah", "David", "Freya", "Jean-Luc", "Audrey"
    };
    static const QStringList kLastNames = {
        "Moreau", "Laurent", "Rossi", "Weber", "Valmont", "Lindqvist", "Richter", "Girard",
        "Ferrari", "Conti", "Berger", "Novak", "Lefevre", "Fontaine", "Bauer", "Sterling",
        "Delacroix", "Vance", "Lindholm", "Chevalier", "Hartmann", "Lombardi", "Renaud", "Pedersen",
        "Al-Mansoor", "Kovalenko", "Keller", "Holm", "Mercier", "Beaumont", "Schmitt", "Bianchi"
    };
    static const QStringList kDocPrefixes = {"FR", "DE", "CH", "UK", "IT", "ES", "NL", "SE", "US", "AT"};
    static const QStringList kNotes = {
        tl("Prefers espresso and sparkling water on boarding."),
        tl("Forward club window seat; vegetarian catering."),
        tl("Direct ramp transfer arranged at arrival FBO."),
        tl("Gluten-free meal requested; carry-on baggage only."),
        tl("Quiet cabin preferred -- working en route."),
        tl("Still water only; allergic to tree nuts."),
        tl("Light Mediterranean platter; 2 hard-shell suitcases."),
        tl("Priority customs pre-clearance confirmed."),
        tl("Hot towel and green tea service after climb."),
        tl("No dietary restrictions; standard bar service."),
        tl("Champagne service requested after level-off."),
        tl("Chauffeur meeting aircraft airside on arrival."),
        tl("Double espresso prior to descent; light briefcase."),
        tl("Executive security escort -- aft seat preferred.")
    };

    QStringList existingNames;
    for (const auto& p : already) {
        existingNames.append(p.fullName.trimmed().toLower());
    }

    QString fullName;
    for (int attempt = 0; attempt < 20; ++attempt) {
        const QString fn = kFirstNames[random.bounded(kFirstNames.size())];
        const QString ln = kLastNames[random.bounded(kLastNames.size())];
        fullName = fn + " " + ln;
        if (!existingNames.contains(fullName.toLower())) break;
    }

    QString role = "VIP";
    if (!already.isEmpty()) {
        const int roll = random.bounded(100);
        if (roll < 30) role = "VIP";
        else if (roll < 82) role = "Guest";
        else if (roll < 92) role = "Security";
        else if (roll < 97) role = "Crew";
        else role = "Medical";
    }

    const QString prefix = kDocPrefixes[random.bounded(kDocPrefixes.size())];
    const QChar c1('A' + random.bounded(26));
    const QChar c2('A' + random.bounded(26));
    const int num = 100000 + random.bounded(900000);
    const QString docRef = QString("%1-%2%3%4").arg(prefix).arg(c1).arg(c2).arg(num);

    const int bagRoll = random.bounded(100);
    bool hasCarryOn = true;
    int bagKg = 8;
    QString bagNote;
    if (bagRoll < 12) {
        hasCarryOn = false;
        bagKg = 0;
        bagNote = tl("Day trip -- no baggage.");
    } else if (bagRoll < 52) {
        hasCarryOn = true;
        bagKg = 7 + random.bounded(4);
        bagNote = tl("Carry-on trolley only.");
    } else if (bagRoll < 88) {
        hasCarryOn = true;
        bagKg = 8 + 14 + random.bounded(10);
        bagNote = tl("Carry-on + 1 checked suitcase.");
    } else {
        hasCarryOn = false;
        bagKg = 15 + random.bounded(10);
        bagNote = tl("1 checked suitcase in aft compartment.");
    }

    QString note;
    if (role == "Security") {
        note = tl("Executive protection escort -- aft seat. ") + bagNote;
    } else if (role == "Medical") {
        note = tl("Flight medic -- medical kit aft. ") + bagNote;
    } else {
        note = kNotes[random.bounded(kNotes.size() - 1)] + " " + bagNote;
    }

    Passenger p;
    p.fullName = fullName;
    p.role = role;
    p.documentRef = docRef;
    p.hasCarryOn = hasCarryOn;
    p.baggageKg = bagKg;
    p.notes = note;
    return p;
}

} // namespace apron
