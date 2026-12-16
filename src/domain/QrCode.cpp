#include "domain/QrCode.h"

#include <QList>
#include <array>
#include <climits>
#include <cstdlib>

namespace apron {
namespace {

// Up to version 5 level L has a single block, so nothing is interleaved.
constexpr std::array<int, 5> kDataCodewords = {19, 34, 55, 80, 108};
constexpr std::array<int, 5> kCheckCodewords = {7, 10, 15, 20, 26};

// Product in GF(256) with the polynomial of the standard, x^8 + x^4 + x^3 + x^2 + 1.
quint8 multiply(quint8 a, quint8 b) {
    int product = 0;
    for (int bit = 7; bit >= 0; --bit) {
        product = (product << 1) ^ ((product >> 7) * 0x11D);
        product ^= ((b >> bit) & 1) * a;
    }
    return static_cast<quint8>(product);
}

// Reed-Solomon remainder of the data.
QByteArray checkCodewords(const QByteArray& data, int count) {
    QByteArray generator(count, '\0');
    generator[count - 1] = 1;
    quint8 root = 1;
    for (int i = 0; i < count; ++i) {
        for (int j = 0; j < count; ++j) {
            quint8 v = multiply(static_cast<quint8>(generator[j]), root);
            if (j + 1 < count) v ^= static_cast<quint8>(generator[j + 1]);
            generator[j] = static_cast<char>(v);
        }
        root = multiply(root, 2);
    }
    QByteArray remainder(count, '\0');
    for (const char byte : data) {
        const auto factor = static_cast<quint8>(byte ^ remainder[0]);
        remainder = remainder.mid(1) + '\0';
        for (int i = 0; i < count; ++i) {
            remainder[i] = static_cast<char>(remainder[i] ^ multiply(static_cast<quint8>(generator[i]), factor));
        }
    }
    return remainder;
}

QByteArray codewords(const QByteArray& text, int version) {
    const int capacity = kDataCodewords[version - 1];
    QList<bool> bits;
    const auto add = [&bits](int value, int count) {
        for (int i = count - 1; i >= 0; --i) bits << (((value >> i) & 1) != 0);
    };
    add(0b0100, 4); // byte mode
    add(static_cast<int>(text.size()), 8);
    for (const char c : text) add(static_cast<quint8>(c), 8);
    add(0, std::min<int>(4, capacity * 8 - static_cast<int>(bits.size())));
    while (bits.size() % 8) bits << false;

    QByteArray data(bits.size() / 8, '\0');
    for (qsizetype i = 0; i < bits.size(); ++i) {
        if (bits[i]) data[i / 8] = static_cast<char>(data[i / 8] | (0x80 >> (i % 8)));
    }
    for (int i = 0; data.size() < capacity; ++i) data += static_cast<char>(i % 2 ? 0x11 : 0xEC);
    return data + checkCodewords(data, kCheckCodewords[version - 1]);
}

class Builder {
public:
    Builder(const QByteArray& text, int version) : m_size(17 + 4 * version) {
        m_dark = m_fixed = QByteArray(m_size * m_size, '\0');
        patterns(version);
        place(codewords(text, version));
        int best = 0;
        int lowest = INT_MAX;
        for (int mask = 0; mask < 8; ++mask) {
            applyMask(mask);
            format(mask);
            if (const int p = penalty(); p < lowest) {
                lowest = p;
                best = mask;
            }
            applyMask(mask); // a second time takes it off again
        }
        applyMask(best);
        format(best);
    }
    QrCode result() const { return {m_size, m_dark}; }

private:
    bool dark(int x, int y) const { return m_dark[y * m_size + x] != 0; }
    void fix(int x, int y, bool on) {
        m_dark[y * m_size + x] = on;
        m_fixed[y * m_size + x] = 1;
    }

    void patterns(int version) {
        for (int i = 0; i < m_size; ++i) {
            fix(6, i, i % 2 == 0);
            fix(i, 6, i % 2 == 0);
        }
        for (const auto& [cx, cy] : {std::pair(3, 3), {m_size - 4, 3}, {3, m_size - 4}}) {
            for (int dy = -4; dy <= 4; ++dy) {
                for (int dx = -4; dx <= 4; ++dx) {
                    const int x = cx + dx, y = cy + dy, ring = std::max(std::abs(dx), std::abs(dy));
                    if (x >= 0 && y >= 0 && x < m_size && y < m_size) fix(x, y, ring != 2 && ring != 4);
                }
            }
        }
        if (version > 1) {
            for (int dy = -2; dy <= 2; ++dy) {
                for (int dx = -2; dx <= 2; ++dx) fix(m_size - 7 + dx, m_size - 7 + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
            }
        }
        format(0); // keeps the places free
    }

    // Error correction level and mask, twice, with their own check bits.
    void format(int mask) {
        const int data = 0b01 << 3 | mask;
        int rest = data;
        for (int i = 0; i < 10; ++i) rest = (rest << 1) ^ ((rest >> 9) * 0x537);
        const int bits = (data << 10 | rest) ^ 0x5412;
        const auto bit = [bits](int i) { return ((bits >> i) & 1) != 0; };
        for (int i = 0; i <= 5; ++i) fix(8, i, bit(i));
        fix(8, 7, bit(6));
        fix(8, 8, bit(7));
        fix(7, 8, bit(8));
        for (int i = 9; i < 15; ++i) fix(14 - i, 8, bit(i));
        for (int i = 0; i < 8; ++i) fix(m_size - 1 - i, 8, bit(i));
        for (int i = 8; i < 15; ++i) fix(8, m_size - 15 + i, bit(i));
        fix(8, m_size - 8, true);
    }

    // Two columns at a time from the right, up and down in turn.
    void place(const QByteArray& bytes) {
        qsizetype i = 0;
        for (int right = m_size - 1; right >= 1; right -= 2) {
            if (right == 6) right = 5;
            for (int step = 0; step < m_size; ++step) {
                const bool up = ((right + 1) & 2) == 0;
                const int y = up ? m_size - 1 - step : step;
                for (const int x : {right, right - 1}) {
                    if (m_fixed[y * m_size + x] || i >= bytes.size() * 8) continue;
                    m_dark[y * m_size + x] = (bytes[i / 8] >> (7 - i % 8)) & 1;
                    ++i;
                }
            }
        }
    }

    void applyMask(int mask) {
        for (int y = 0; y < m_size; ++y) {
            for (int x = 0; x < m_size; ++x) {
                if (m_fixed[y * m_size + x]) continue;
                bool flip = false;
                switch (mask) {
                    case 0: flip = (x + y) % 2 == 0; break;
                    case 1: flip = y % 2 == 0; break;
                    case 2: flip = x % 3 == 0; break;
                    case 3: flip = (x + y) % 3 == 0; break;
                    case 4: flip = (x / 3 + y / 2) % 2 == 0; break;
                    case 5: flip = x * y % 2 + x * y % 3 == 0; break;
                    case 6: flip = (x * y % 2 + x * y % 3) % 2 == 0; break;
                    case 7: flip = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
                }
                if (flip) m_dark[y * m_size + x] = !m_dark[y * m_size + x];
            }
        }
    }

    // Patterns that are hard to read: long runs, blocks, look-alikes of the corner marks, too much of one colour.
    int penalty() const {
        int sum = 0;
        int count = 0;
        for (const bool rows : {true, false}) {
            for (int a = 0; a < m_size; ++a) {
                int run = 0;
                int history = 0; // the last eleven modules as bits
                for (int b = 0; b < m_size; ++b) {
                    const bool on = rows ? dark(b, a) : dark(a, b);
                    const bool same = b > 0 && on == (rows ? dark(b - 1, a) : dark(a, b - 1));
                    run = same ? run + 1 : 1;
                    if (run == 5) sum += 3;
                    else if (run > 5) ++sum;
                    history = (history << 1 | (on ? 1 : 0)) & 0x7FF;
                    if (b >= 10 && (history == 0b10111010000 || history == 0b00001011101)) sum += 40;
                    if (rows && on) ++count;
                }
            }
        }
        for (int y = 0; y + 1 < m_size; ++y) {
            for (int x = 0; x + 1 < m_size; ++x) {
                const bool on = dark(x, y);
                if (on == dark(x + 1, y) && on == dark(x, y + 1) && on == dark(x + 1, y + 1)) sum += 3;
            }
        }
        const int total = m_size * m_size;
        return sum + std::abs(count * 20 - total * 10) / total * 10;
    }

    int m_size;
    QByteArray m_dark;
    QByteArray m_fixed;
};

} // namespace

std::optional<QrCode> encodeQrCode(const QByteArray& text) {
    for (int version = 1; version <= static_cast<int>(kDataCodewords.size()); ++version) {
        if (text.size() + 2 <= kDataCodewords[version - 1]) return Builder(text, version).result();
    }
    return std::nullopt;
}

} // namespace apron
