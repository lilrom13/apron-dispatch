#include "GribDecoder.h"

#include <openjpeg.h>

#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace apron {

namespace {

constexpr qint64 kMaxGridPoints = 4'000'000;

// A byte range with checked big-endian reads. GRIB numbers octets from 1, and so do the calls below,
// which makes them easy to compare with the WMO tables. Reading past the end sets `bad`.
struct Octets {
    const uchar* data = nullptr;
    qint64 size = 0;
    mutable bool bad = false;

    quint64 u(qint64 octet, int count) const {
        if (octet < 1 || octet - 1 + count > size) {
            bad = true;
            return 0;
        }
        quint64 v = 0;
        for (int i = 0; i < count; ++i) v = (v << 8) | data[octet - 1 + i];
        return v;
    }
    // GRIB stores negative numbers as sign bit + magnitude, not two's complement.
    qint64 s(qint64 octet, int count) const {
        const quint64 v = u(octet, count);
        const quint64 sign = quint64(1) << (count * 8 - 1);
        return (v & sign) ? -static_cast<qint64>(v & (sign - 1)) : static_cast<qint64>(v);
    }
    float f32(qint64 octet) const {
        const auto raw = static_cast<quint32>(u(octet, 4));
        float v = 0.0f;
        std::memcpy(&v, &raw, 4);
        return v;
    }
};

struct BitReader {
    const uchar* data;
    qint64 bitCount;
    qint64 pos = 0;
    bool bad = false;

    quint32 read(int bits) {
        if (bits == 0) return 0;
        if (bits > 32 || pos + bits > bitCount) {
            bad = true;
            return 0;
        }
        quint64 v = 0;
        for (int need = bits; need > 0;) {
            const int offset = static_cast<int>(pos & 7);
            const int take = std::min(need, 8 - offset);
            v = (v << take) | ((data[pos >> 3] >> (8 - offset - take)) & ((1u << take) - 1));
            pos += take;
            need -= take;
        }
        return static_cast<quint32>(v);
    }
    void alignToByte() { pos = (pos + 7) & ~qint64(7); }
};

// OpenJPEG reads from this instead of a file.
struct MemoryStream {
    const uchar* data;
    qint64 size;
    qint64 pos = 0;

    static OPJ_SIZE_T read(void* to, OPJ_SIZE_T count, void* self) {
        auto* m = static_cast<MemoryStream*>(self);
        const qint64 n = std::min<qint64>(static_cast<qint64>(count), m->size - m->pos);
        if (n <= 0) return static_cast<OPJ_SIZE_T>(-1);
        std::memcpy(to, m->data + m->pos, n);
        m->pos += n;
        return static_cast<OPJ_SIZE_T>(n);
    }
    static OPJ_OFF_T skip(OPJ_OFF_T count, void* self) {
        auto* m = static_cast<MemoryStream*>(self);
        if (count < 0 || count > m->size - m->pos) return -1;
        m->pos += count;
        return count;
    }
    static OPJ_BOOL seek(OPJ_OFF_T to, void* self) {
        auto* m = static_cast<MemoryStream*>(self);
        if (to < 0 || to > m->size) return OPJ_FALSE;
        m->pos = to;
        return OPJ_TRUE;
    }
};

// Data representation template 5.40: the numbers are the pixels of a JPEG 2000 image.
bool unpackJpeg2000(const Octets& s5, const Octets& s7, qint64 points, QList<float>& out) {
    if (static_cast<qint64>(s5.u(6, 4)) != points || points < 1) return false;
    const double decimal = std::pow(10.0, static_cast<double>(s5.s(18, 2)));
    const double offset = s5.f32(12) / decimal;
    const double scale = std::pow(2.0, static_cast<double>(s5.s(16, 2))) / decimal;
    const int bits = static_cast<int>(s5.u(20, 1));
    if (s5.bad || bits > 31) return false;
    if (bits == 0) { // every point has the same value
        out.fill(static_cast<float>(offset), points);
        return true;
    }

    MemoryStream memory{s7.data + 5, s7.size - 5};
    const std::unique_ptr<opj_stream_t, decltype(&opj_stream_destroy)> stream(opj_stream_default_create(OPJ_TRUE), &opj_stream_destroy);
    const std::unique_ptr<opj_codec_t, decltype(&opj_destroy_codec)> codec(opj_create_decompress(OPJ_CODEC_J2K), &opj_destroy_codec);
    if (!stream || !codec) return false;
    opj_stream_set_user_data(stream.get(), &memory, nullptr);
    opj_stream_set_user_data_length(stream.get(), static_cast<OPJ_UINT64>(memory.size));
    opj_stream_set_read_function(stream.get(), &MemoryStream::read);
    opj_stream_set_skip_function(stream.get(), &MemoryStream::skip);
    opj_stream_set_seek_function(stream.get(), &MemoryStream::seek);

    opj_dparameters_t parameters;
    opj_set_default_decoder_parameters(&parameters);
    if (!opj_setup_decoder(codec.get(), &parameters)) return false;
    opj_codec_set_threads(codec.get(), std::clamp(opj_get_num_cpus(), 1, 8));
    opj_image_t* raw = nullptr;
    const bool headerOk = opj_read_header(stream.get(), codec.get(), &raw);
    const std::unique_ptr<opj_image_t, decltype(&opj_image_destroy)> image(raw, &opj_image_destroy);
    // Checked before decoding: a damaged header must not make it reserve memory for a huge picture
    const auto fits = [&image, points]() {
        return image->numcomps == 1 && qint64(image->comps[0].w) * image->comps[0].h == points;
    };
    if (!headerOk || !image || !fits()) return false;
    if (!opj_decode(codec.get(), stream.get(), image.get()) || !fits() || !image->comps[0].data) return false;

    out.resize(points);
    const OPJ_INT32* pixel = image->comps[0].data;
    for (float& v : out) v = static_cast<float>(offset + *pixel++ * scale);
    return true;
}

bool unpackComplex(const Octets& s5, const Octets& s7, qint64 points, QList<float>& out);

bool unpackValues(const Octets& s5, const Octets& s7, qint64 points, QList<float>& out) {
    constexpr quint64 kJpeg2000 = 40;
    return s5.u(10, 2) == kJpeg2000 ? unpackJpeg2000(s5, s7, points, out) : unpackComplex(s5, s7, points, out);
}

// Data representation template 5.3: complex packing with first or second order spatial differencing.
bool unpackComplex(const Octets& s5, const Octets& s7, qint64 points, QList<float>& out) {
    if (s5.u(10, 2) != 3 || static_cast<qint64>(s5.u(6, 4)) != points) return false;
    const double reference = s5.f32(12);
    const double scale = std::pow(2.0, static_cast<double>(s5.s(16, 2))) /
                         std::pow(10.0, static_cast<double>(s5.s(18, 2)));
    const double offset = reference / std::pow(10.0, static_cast<double>(s5.s(18, 2)));
    const int refBits = static_cast<int>(s5.u(20, 1));
    const auto missingValues = s5.u(23, 1);
    const auto groups = static_cast<qint64>(s5.u(32, 4));
    const int widthRef = static_cast<int>(s5.u(36, 1));
    const int widthBits = static_cast<int>(s5.u(37, 1));
    const auto lengthRef = static_cast<qint64>(s5.u(38, 4));
    const auto lengthStep = static_cast<qint64>(s5.u(42, 1));
    const auto lastLength = static_cast<qint64>(s5.u(43, 4));
    const int lengthBits = static_cast<int>(s5.u(47, 1));
    const int order = static_cast<int>(s5.u(48, 1));
    const int extraOctets = static_cast<int>(s5.u(49, 1));
    if (s5.bad || missingValues != 0 || groups < 1 || groups > points || points <= order ||
        (order != 1 && order != 2) || extraOctets < 1 || extraOctets > 4) {
        return false;
    }

    // Section 7: the first value(s) and the smallest difference, then the packed groups.
    qint64 octet = 6;
    qint64 first[2] = {0, 0};
    for (int i = 0; i < order; ++i, octet += extraOctets) first[i] = s7.s(octet, extraOctets);
    const qint64 smallestDiff = s7.s(octet, extraOctets);
    octet += extraOctets;
    if (s7.bad || octet - 1 > s7.size) return false;

    BitReader bits{s7.data + octet - 1, (s7.size - octet + 1) * 8};
    std::vector<quint32> refs(groups), widths(groups);
    std::vector<qint64> lengths(groups);
    for (auto& r : refs) r = bits.read(refBits);
    bits.alignToByte();
    for (auto& w : widths) w = widthRef + bits.read(widthBits);
    bits.alignToByte();
    for (auto& l : lengths) l = lengthRef + lengthStep * bits.read(lengthBits);
    bits.alignToByte();
    lengths.back() = lastLength;
    if (bits.bad) return false;

    out.resize(points);
    qint64 n = 0;
    qint64 prev1 = 0, prev2 = 0;
    for (qint64 g = 0; g < groups; ++g) {
        if (lengths[g] < 0 || lengths[g] > points - n || widths[g] > 32) return false;
        for (qint64 i = 0; i < lengths[g]; ++i, ++n) {
            qint64 v = static_cast<qint64>(refs[g]) + bits.read(static_cast<int>(widths[g]));
            if (n < order) v = first[n];
            else v += smallestDiff + (order == 1 ? prev1 : 2 * prev1 - prev2);
            // Corrupt data makes the running sum explode; real fields stay far below this.
            if (std::abs(v) > (qint64(1) << 40)) return false;
            prev2 = prev1;
            prev1 = v;
            out[n] = static_cast<float>(offset + static_cast<double>(v) * scale);
        }
        if (bits.bad) return false;
    }
    return n == points;
}

// Section 6: one bit per grid point, set where the point has a value.
bool unpackWithBitmap(const Octets& s5, const Octets& s6, const Octets& s7, qint64 points, QList<float>& out) {
    if (s6.size - 6 < (points + 7) / 8) return false;
    const auto present = [&s6](qint64 i) { return (s6.data[6 + (i >> 3)] >> (7 - (i & 7))) & 1; };
    qint64 count = 0;
    for (qint64 i = 0; i < points; ++i) count += present(i);
    QList<float> packed;
    if (!unpackValues(s5, s7, count, packed)) return false;
    out.fill(std::numeric_limits<float>::quiet_NaN(), points);
    const float* next = packed.constData();
    float* v = out.data();
    for (qint64 i = 0; i < points; ++i) {
        if (present(i)) v[i] = *next++;
    }
    return true;
}

std::optional<GribField> decodeMessage(const uchar* msg, qint64 size, const std::function<bool(const GribField&)>& wanted) {
    GribField field;
    field.discipline = msg[6];
    QDateTime reference;
    bool haveGrid = false, haveTime = false, haveValues = false, southToNorth = false;
    Octets s5, bitmap;

    for (qint64 pos = 16; pos + 4 < size;) {
        const Octets s{msg + pos, size - pos};
        const auto length = static_cast<qint64>(s.u(1, 4));
        if (length < 5 || length > size - pos) return std::nullopt;
        const Octets sec{msg + pos, length};
        switch (sec.u(5, 1)) {
            case 1:
                reference = QDateTime(QDate(int(sec.u(13, 2)), int(sec.u(15, 1)), int(sec.u(16, 1))),
                                      QTime(int(sec.u(17, 1)), int(sec.u(18, 1)), int(sec.u(19, 1))), QTimeZone::utc());
                break;
            case 3: {
                const double lat1 = sec.s(47, 4) / 1e6;
                const double lat2 = sec.s(56, 4) / 1e6;
                const double stepLon = sec.u(64, 4) / 1e6;
                const double stepLat = sec.u(68, 4) / 1e6;
                const auto scan = sec.u(72, 1);
                const auto columns = static_cast<qint64>(sec.u(31, 4));
                const auto rows = static_cast<qint64>(sec.u(35, 4));
                // Whole-globe lat/lon grids only, rows stored one after the other from west to east.
                if (sec.bad || sec.u(13, 2) != 0 || (scan & ~quint64(0x40)) != 0 || columns < 2 || rows < 2 ||
                    columns > kMaxGridPoints / rows || stepLon <= 0.0 || std::abs(stepLon - stepLat) > 1e-6 ||
                    std::abs(columns * stepLon - 360.0) > 1e-3) {
                    return std::nullopt;
                }
                southToNorth = (scan & 0x40) != 0;
                field.grid.columns = static_cast<int>(columns);
                field.grid.rows = static_cast<int>(rows);
                field.grid.northLat = std::max(lat1, lat2);
                field.grid.westLon = sec.s(51, 4) / 1e6;
                field.grid.stepDeg = stepLon;
                haveGrid = true;
                haveValues = false; // values that came before belong to another grid
                break;
            }
            case 4: {
                constexpr quint64 kHours = 1;
                const auto form = sec.u(8, 2);
                if ((form != 0 && form != 8) || sec.u(18, 1) != kHours || !reference.isValid()) return std::nullopt;
                field.category = static_cast<int>(sec.u(10, 1));
                field.parameter = static_cast<int>(sec.u(11, 1));
                field.levelType = static_cast<int>(sec.u(23, 1));
                field.level = static_cast<double>(sec.s(25, 4)) / std::pow(10.0, static_cast<double>(sec.s(24, 1)));
                field.average = form == 8;
                field.validUtc = !field.average
                    ? reference.addSecs(static_cast<qint64>(sec.u(19, 4)) * 3600)
                    : QDateTime(QDate(int(sec.u(35, 2)), int(sec.u(37, 1)), int(sec.u(38, 1))), // end of the period
                                QTime(int(sec.u(39, 1)), int(sec.u(40, 1)), int(sec.u(41, 1))), QTimeZone::utc());
                haveTime = true;
                break;
            }
            case 5:
                s5 = sec;
                break;
            case 6:
                if (sec.u(6, 1) == 0) bitmap = sec;
                else if (sec.u(6, 1) != 255) return std::nullopt; // 255: every grid point has a value
                break;
            case 7: {
                if (!haveGrid || !haveTime || !s5.data || (wanted && !wanted(field))) return std::nullopt;
                const qint64 points = qint64(field.grid.columns) * field.grid.rows;
                haveValues = bitmap.data ? unpackWithBitmap(s5, bitmap, sec, points, field.grid.values)
                                         : unpackValues(s5, sec, points, field.grid.values);
                break;
            }
            default:
                break;
        }
        if (sec.bad) return std::nullopt;
        pos += length;
    }
    if (!haveTime || !haveValues) return std::nullopt;

    if (southToNorth) {
        const int cols = field.grid.columns;
        float* v = field.grid.values.data();
        for (int top = 0, bottom = field.grid.rows - 1; top < bottom; ++top, --bottom) {
            std::swap_ranges(v + qint64(top) * cols, v + qint64(top + 1) * cols, v + qint64(bottom) * cols);
        }
    }
    return field;
}

} // namespace

QList<GribField> decodeGribFile(const QByteArray& bytes, const std::function<bool(const GribField&)>& wanted) {
    QList<GribField> fields;
    const auto* data = reinterpret_cast<const uchar*>(bytes.constData());
    const qint64 size = bytes.size();
    for (qint64 pos = 0; pos + 20 <= size;) {
        const Octets head{data + pos, size - pos};
        if (std::memcmp(data + pos, "GRIB", 4) != 0 || head.u(8, 1) != 2) break;
        const auto length = static_cast<qint64>(head.u(9, 8));
        if (length < 20 || length > size - pos) break;
        if (std::memcmp(data + pos + length - 4, "7777", 4) != 0) break;
        if (auto field = decodeMessage(data + pos, length, wanted)) fields.append(std::move(*field));
        pos += length;
    }
    return fields;
}

} // namespace apron
