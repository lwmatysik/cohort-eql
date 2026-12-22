#pragma once
// A QR code for a short text (the phone view's link): byte mode, error correction M, versions 1-6.
#include <QByteArray>

#include <vector>

namespace eqb::ui::qr {

struct Code {
    int size = 0;                // modules a side; 0: the text is too long (over 106 bytes)
    std::vector<uint8_t> dark;  // size * size, row by row
    bool at(int x, int y) const { return dark[static_cast<size_t>(y * size + x)] != 0; }
};

Code encode(const QByteArray& text);

}  // namespace eqb::ui::qr
