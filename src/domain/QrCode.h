#pragma once

#include <QByteArray>
#include <optional>

namespace apron {

// A QR code (ISO/IEC 18004) without its quiet zone, which must be four modules wide around it.
struct QrCode {
    int size = 0;       // modules on each side
    QByteArray modules; // size x size, row by row; 1 = dark

    bool dark(int x, int y) const { return modules[y * size + x] != 0; }
};

// Byte mode, error correction level L, versions 1 to 5: up to 106 bytes, enough for an address on the
// local network. Longer texts give nothing.
std::optional<QrCode> encodeQrCode(const QByteArray& text);

} // namespace apron
