#pragma once

#include <QByteArray>
#include <QList>

// A GRIB2 message for a 4 x 3 world grid, packed the way X-Plane's files are (template 5.3, second
// order differences, one group). Reference time 15 December 2026 12:00 UTC.
// With a bitmap, only the points set in it have a value in `v`.
struct GribLevel {
    int type = 0;
    int value = 0;
    bool average = false; // of the hours before
    QByteArray bitmap;
    QByteArray jpeg2000; // the packed values, instead of `v`
};
inline QByteArray gribMessage(int category, int parameter, int forecastHours, const QList<qint64>& v, const GribLevel& level = {}) {
    const auto be = [](quint64 value, int bytes) {
        QByteArray b;
        for (int i = bytes - 1; i >= 0; --i) b.append(static_cast<char>((value >> (8 * i)) & 0xFF));
        return b;
    };
    const auto signedBe = [&](qint64 value, int bytes) {
        return be(value < 0 ? (quint64(1) << (bytes * 8 - 1)) | quint64(-value) : quint64(value), bytes);
    };
    const auto section = [&](int number, const QByteArray& body) { return be(body.size() + 5, 4) + be(number, 1) + body; };

    QList<qint64> diff;
    for (int i = 2; i < v.size(); ++i) diff << v[i] - 2 * v[i - 1] + v[i - 2];
    const qint64 smallest = *std::min_element(diff.cbegin(), diff.cend());
    QByteArray packed = signedBe(v[0], 2) + signedBe(v[1], 2) + signedBe(smallest, 2);
    packed += be(0, 1);          // group reference (8 bits); width and length need no bits
    packed += be(0, 4);          // the first two values are in the header
    for (const qint64 d : diff) packed += be(d - smallest, 2);

    const QByteArray body =
        section(1, be(7, 2) + be(0, 2) + be(2, 1) + be(1, 1) + be(1, 1) + be(2026, 2) + be(12, 1) + be(15, 1) + be(12, 1) + be(0, 4)) +
        section(3, be(0, 1) + be(12, 4) + be(0, 2) + be(0, 2) + QByteArray(16, '\0') + be(4, 4) + be(3, 4) + QByteArray(8, '\0') +
                       signedBe(90000000, 4) + be(0, 4) + be(48, 1) + signedBe(-90000000, 4) + be(270000000, 4) +
                       be(90000000, 4) + be(90000000, 4) + be(0, 1)) +
        section(4, be(0, 2) + be(level.average ? 8 : 0, 2) + be(category, 1) + be(parameter, 1) + QByteArray(6, '\0') + be(1, 1) +
                       be(level.average ? 0 : forecastHours, 4) + be(level.type, 1) + be(0, 1) + be(level.value, 4) + QByteArray(6, '\0') +
                       (level.average ? be(2026, 2) + be(12, 1) + be(15, 1) + be(12 + forecastHours, 1) + be(0, 2) + QByteArray(17, '\0')
                                      : QByteArray())) +
        (!level.jpeg2000.isEmpty() ? section(5, be(12, 4) + be(40, 2) + be(0, 4) + be(0, 2) + be(2, 2) + be(8, 1) + be(0, 1) + be(0, 1) + be(255, 1)) :
        section(5, be(v.size(), 4) + be(3, 2) + be(0, 4) + be(0, 2) + be(0, 2) + be(8, 1) + be(0, 1) + be(1, 1) + be(0, 1) +
                       be(0, 8) + be(1, 4) + be(16, 1) + be(0, 1) + be(v.size(), 4) + be(1, 1) + be(v.size(), 4) + be(0, 1) +
                       be(2, 1) + be(2, 1))) +
        section(6, level.bitmap.isEmpty() ? be(255, 1) : be(0, 1) + level.bitmap) +
        section(7, level.jpeg2000.isEmpty() ? packed : level.jpeg2000);
    return "GRIB" + be(0, 2) + be(0, 1) + be(2, 1) + be(body.size() + 20, 8) + body + "7777";
}
