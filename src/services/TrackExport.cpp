#include "TrackExport.h"
#include "domain/Language.h"

#include <QDateTime>
#include <QSaveFile>
#include <QTimeZone>
#include <QXmlStreamWriter>

namespace apron {

namespace {
constexpr double kMetresPerFoot = 0.3048;
QString degrees(double v) { return QString::number(v, 'f', 6); }
QString metres(double feet) { return QString::number(feet * kMetresPerFoot, 'f', 1); }
QString utc(qint64 epochSec) { return QDateTime::fromSecsSinceEpoch(epochSec, QTimeZone::utc()).toString("yyyy-MM-ddTHH:mm:ss") + "Z"; }
} // namespace

QByteArray trackAsGpx(const QList<TrackPoint>& track, const QString& name) {
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement("gpx");
    xml.writeDefaultNamespace("http://www.topografix.com/GPX/1/1");
    xml.writeAttribute("version", "1.1");
    xml.writeAttribute("creator", "Apron Dispatch");
    xml.writeStartElement("trk");
    xml.writeTextElement("name", name);
    xml.writeStartElement("trkseg");
    for (const TrackPoint& p : track) {
        xml.writeStartElement("trkpt");
        xml.writeAttribute("lat", degrees(p.latitude));
        xml.writeAttribute("lon", degrees(p.longitude));
        xml.writeTextElement("ele", metres(p.altitudeMslFt));
        if (p.epochSec > 0) xml.writeTextElement("time", utc(p.epochSec));
        xml.writeEndElement();
    }
    xml.writeEndDocument();
    return out;
}

QByteArray trackAsKml(const QList<TrackPoint>& track, const QString& name, const QString& description) {
    const auto position = [](const TrackPoint& p) { return degrees(p.longitude) + "," + degrees(p.latitude) + "," + metres(p.altitudeMslFt); };
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement("kml");
    xml.writeDefaultNamespace("http://www.opengis.net/kml/2.2");
    xml.writeStartElement("Document");
    xml.writeTextElement("name", name);
    xml.writeTextElement("description", description);
    xml.writeStartElement("Style");
    xml.writeAttribute("id", "track");
    xml.writeStartElement("LineStyle");
    xml.writeTextElement("color", "ff3072f4"); // alpha, blue, green, red
    xml.writeTextElement("width", "3");
    xml.writeEndElement();
    xml.writeStartElement("PolyStyle");
    xml.writeTextElement("color", "403072f4");
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeStartElement("Placemark");
    xml.writeTextElement("name", name);
    xml.writeTextElement("styleUrl", "#track");
    xml.writeStartElement("LineString");
    xml.writeTextElement("extrude", "1"); // the curtain down to the ground shows the height
    xml.writeTextElement("altitudeMode", "absolute");
    QStringList points;
    for (const TrackPoint& p : track) points << position(p);
    xml.writeTextElement("coordinates", points.join(' '));
    xml.writeEndElement();
    xml.writeEndElement();
    const auto end = [&](const QString& title, const TrackPoint& p) {
        xml.writeStartElement("Placemark");
        xml.writeTextElement("name", p.epochSec > 0 ? title + " " + utc(p.epochSec).mid(11, 5) + "Z" : title);
        xml.writeStartElement("Point");
        xml.writeTextElement("coordinates", position(p));
        xml.writeEndElement();
        xml.writeEndElement();
    };
    if (!track.isEmpty()) {
        end(tl("Start"), track.first());
        end("End", track.last());
    }
    xml.writeEndDocument();
    return out;
}

bool exportTrack(const QString& path, const QList<TrackPoint>& track, const QString& name, const QString& description, QString* error) {
    const QByteArray data = path.endsWith(".kml", Qt::CaseInsensitive) ? trackAsKml(track, name, description) : trackAsGpx(track, name);
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit()) return true;
    if (error) *error = file.errorString();
    return false;
}

} // namespace apron
