#include "input.hpp"

#include "hardware.hpp"

namespace {
uint16_t lastPad, pressed;
}

uint16_t pollPad() {
    const uint16_t pad = readComm(kPad);
    pressed = static_cast<uint16_t>(pressed | (pad & ~lastPad));
    lastPad = pad;
    return pad;
}

uint16_t takePressed() {
    const uint16_t result = pressed;
    pressed = 0;
    return result;
}
