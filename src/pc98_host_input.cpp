#include "pm2/pc98_host_input.hpp"

#include <algorithm>
#include <iterator>

namespace pm2 {
namespace {

struct MatrixBit {
    Pc98HostKey key;
    std::uint8_t byte;
    std::uint8_t mask;
};

// NP2kai sdl/kbtrans.c PC-98 scan codes, transposed by V98KEYBO KEY_CODE_SET.
constexpr MatrixBit kMatrixBits[] = {
    {Pc98HostKey::ArrowLeft, 11, 0x08},
    {Pc98HostKey::ArrowRight, 12, 0x08},
    {Pc98HostKey::ArrowUp, 10, 0x08},
    {Pc98HostKey::ArrowDown, 13, 0x08},
    {Pc98HostKey::Digit2, 2, 0x01},
    {Pc98HostKey::Digit4, 4, 0x01},
    {Pc98HostKey::Digit6, 6, 0x01},
    {Pc98HostKey::Digit8, 8, 0x01},
    {Pc98HostKey::Z, 9, 0x04},
    {Pc98HostKey::X, 10, 0x04},
    {Pc98HostKey::Space, 4, 0x08},
    {Pc98HostKey::Enter, 12, 0x02},
    {Pc98HostKey::PageUp, 6, 0x08},
    {Pc98HostKey::Insert, 8, 0x08},
    {Pc98HostKey::Escape, 0, 0x01},
    {Pc98HostKey::Tab, 15, 0x01},
    {Pc98HostKey::PageDown, 7, 0x08},
    {Pc98HostKey::Delete, 9, 0x08},
    {Pc98HostKey::Digit0, 10, 0x01},
    {Pc98HostKey::Digit1, 1, 0x01},
    {Pc98HostKey::Digit3, 3, 0x01},
    {Pc98HostKey::Digit5, 5, 0x01},
    {Pc98HostKey::Digit7, 7, 0x01},
    {Pc98HostKey::Digit9, 9, 0x01},
    {Pc98HostKey::Numpad0, 14, 0x10},
    {Pc98HostKey::Numpad1, 10, 0x10},
    {Pc98HostKey::Numpad2, 11, 0x10},
    {Pc98HostKey::Numpad3, 12, 0x10},
    {Pc98HostKey::Numpad4, 6, 0x10},
    {Pc98HostKey::Numpad5, 7, 0x10},
    {Pc98HostKey::Numpad6, 8, 0x10},
    {Pc98HostKey::Numpad7, 2, 0x10},
    {Pc98HostKey::Numpad8, 3, 0x10},
    {Pc98HostKey::Numpad9, 4, 0x10},
    {Pc98HostKey::Home, 14, 0x08},
    {Pc98HostKey::Help, 15, 0x08},
    {Pc98HostKey::MainPlus, 6, 0x04},
    {Pc98HostKey::NumpadPlus, 9, 0x10},
    {Pc98HostKey::Stop, 0, 0x40},
    // V98KEYBO KEY_CODE_SET: byte=scan&15, bit=scan>>4.
    {Pc98HostKey::O, 8, 0x02},   // 18h
    {Pc98HostKey::M, 15, 0x04},  // 2fh
    {Pc98HostKey::Y, 5, 0x02},   // 15h
    {Pc98HostKey::F3, 4, 0x40},  // 64h
    {Pc98HostKey::NumpadDivide, 1, 0x10}, // 41h
};

constexpr MatrixBit kTopDigits[] = {
    {Pc98HostKey::Digit0, 10, 0x01},
    {Pc98HostKey::Digit1, 1, 0x01},
    {Pc98HostKey::Digit2, 2, 0x01},
    {Pc98HostKey::Digit3, 3, 0x01},
    {Pc98HostKey::Digit4, 4, 0x01},
    {Pc98HostKey::Digit5, 5, 0x01},
    {Pc98HostKey::Digit6, 6, 0x01},
    {Pc98HostKey::Digit7, 7, 0x01},
    {Pc98HostKey::Digit8, 8, 0x01},
    {Pc98HostKey::Digit9, 9, 0x01},
};

constexpr MatrixBit kNumpadDigits[] = {
    {Pc98HostKey::Numpad0, 14, 0x10},
    {Pc98HostKey::Numpad1, 10, 0x10},
    {Pc98HostKey::Numpad2, 11, 0x10},
    {Pc98HostKey::Numpad3, 12, 0x10},
    {Pc98HostKey::Numpad4, 6, 0x10},
    {Pc98HostKey::Numpad5, 7, 0x10},
    {Pc98HostKey::Numpad6, 8, 0x10},
    {Pc98HostKey::Numpad7, 2, 0x10},
    {Pc98HostKey::Numpad8, 3, 0x10},
    {Pc98HostKey::Numpad9, 4, 0x10},
};

bool matrixDown(const std::array<std::uint8_t, 16>& table,
                std::uint8_t byte, std::uint8_t mask) noexcept {
    return (table[byte] & mask) != 0;
}

} // namespace

void Pc98HostInput::setKeyPressed(Pc98HostKey key, bool pressed) noexcept {
    const auto index = static_cast<std::size_t>(key);
    if (index >= pressed_.size()) return;
    pressed_[index] = pressed;
    if (!keyboardScanningEnabled_) return;
    rebuildKeyTable();
    updateKeyboardLocate();
    updateKeyboardButtons();
}

void Pc98HostInput::clearKeys() noexcept {
    pressed_.fill(false);
    if (!keyboardScanningEnabled_) return;
    rebuildKeyTable();
    updateKeyboardLocate();
    updateKeyboardButtons();
}

void Pc98HostInput::startKeyboard() noexcept {
    keyboardScanningEnabled_ = true;
    rebuildKeyTable();
    updateKeyboardLocate();
    updateKeyboardButtons();
}

void Pc98HostInput::rebuildKeyTable() noexcept {
    keyTable_.fill(0);
    for (const auto& entry : kMatrixBits) {
        if (pressed_[static_cast<std::size_t>(entry.key)])
            keyTable_[entry.byte] |= entry.mask;
    }
    if (pressed_[static_cast<std::size_t>(Pc98HostKey::LeftShift)] ||
        pressed_[static_cast<std::size_t>(Pc98HostKey::RightShift)]) {
        keyTable_[0] |= 0x80;
    }
}

void Pc98HostInput::updateKeyboardLocate() noexcept {
    // KEY_LOCATE runs on key IRQ even while KEY_MOUSE_FLAG is set.
    const auto down = [this](int byte, std::uint8_t mask) {
        return matrixDown(keyTable_, byte, mask);
    };
    keyboardDirectionX_ = int(down(12, 8)) + int(down(8, 16)) -
                          int(down(11, 8)) - int(down(6, 16));
    keyboardDirectionY_ = int(down(13, 8)) + int(down(11, 16)) -
                          int(down(10, 8)) - int(down(3, 16));
    constexpr std::array<std::array<std::uint8_t, 3>, 5> leftKeys{{
        {{9, 0x04, 0}}, {{4, 0x08, 0}}, {{12, 0x02, 0}},
        {{6, 0x08, 0}}, {{8, 0x08, 0}},
    }};
    constexpr std::array<std::array<std::uint8_t, 3>, 5> rightKeys{{
        {{10, 0x04, 0}}, {{0, 0x01, 0}}, {{15, 0x01, 0}},
        {{7, 0x08, 0}}, {{9, 0x08, 0}},
    }};
    const auto leftDown = std::any_of(
        leftKeys.begin(), leftKeys.end(), [this](const auto& bit) {
            return matrixDown(keyTable_, bit[0], bit[1]);
        });
    const auto rightDown = std::any_of(
        rightKeys.begin(), rightKeys.end(), [this](const auto& bit) {
            return matrixDown(keyTable_, bit[0], bit[1]);
        });
    keyboardLocatedButtons_ = {leftDown, rightDown};
}

void Pc98HostInput::updateKeyboardButtons() noexcept {
    // Host event edges also publish masks for the existing UI bridge.
    // Timer updates consume the resident KEY_LOCATE result, not KYTBLS.
    if (!keyboardMouseEnabled_) return;
    setKeyboardMouseButtons(keyboardLocatedButtons_.leftDown,
                            keyboardLocatedButtons_.rightDown);
}

void Pc98HostInput::setPhysicalMousePosition(int x, int y) noexcept {
    hostPhysicalX_ = x;
    hostPhysicalY_ = y;
    if (!physicalMouseEnabled_) return;

    // MOUSE_INT61..77 compares the unclamped coordinate with the previous
    // IRQ's clamped coordinate. Direction is an accumulator, not a sign.
    // SDL supplies absolute coordinates rather than an 8255 relative count.
    const auto deltaX = static_cast<std::int64_t>(x) - previousMouseSampleX_;
    const auto deltaY = static_cast<std::int64_t>(y) - previousMouseSampleY_;
    const auto accumulate = [](int direction, std::int64_t delta) {
        const int step = delta > 1 ? 1 : (delta < -1 ? -1 : 0);
        return std::clamp(direction + step, -1, 1);
    };
    mouseState_.directionX = accumulate(mouseState_.directionX, deltaX);
    mouseState_.directionY = accumulate(mouseState_.directionY, deltaY);
    mouseState_.x = x;
    mouseState_.y = y;
    clampPosition();
    previousMouseSampleX_ = mouseState_.x;
    previousMouseSampleY_ = mouseState_.y;
}

void Pc98HostInput::startPhysicalMouse() noexcept {
    if (physicalMouseEnabled_) return;
    physicalMouseEnabled_ = true;
    setPhysicalMousePosition(hostPhysicalX_, hostPhysicalY_);
    setPhysicalMouseButtons(hostPhysicalLeftDown_, hostPhysicalRightDown_);
}

void Pc98HostInput::stopPhysicalMouse() noexcept {
    physicalMouseEnabled_ = false;
}

void Pc98HostInput::setMouseCoordinates(int x, int y) noexcept {
    // V98MUSSET writes MOUSEX/MOUSEY directly. It neither changes direction
    // history nor clamps to the current MUSAREA bounds.
    mouseState_.x = x;
    mouseState_.y = y;
}

void Pc98HostInput::setPhysicalMouseButtons(bool leftDown,
                                           bool rightDown) noexcept {
    hostPhysicalLeftDown_ = leftDown;
    hostPhysicalRightDown_ = rightDown;
    if (!physicalMouseEnabled_) return;

    mouseState_.physicalLeftDown = leftDown;
    mouseState_.physicalRightDown = rightDown;
    latchedLeftDown_ = latchedLeftDown_ || leftDown;
    latchedRightDown_ = latchedRightDown_ || rightDown;
}

void Pc98HostInput::setKeyboardMouseButtons(bool leftDown,
                                            bool rightDown) noexcept {
    // V98MUSSTB writes MBTNLS/MBTNRS and ANDs the one-shot masks
    // unconditionally; only the automatic keyboard caller is gated.
    mouseState_.keyboardLeftDown = leftDown;
    mouseState_.keyboardRightDown = rightDown;
    latchedLeftDown_ = latchedLeftDown_ || leftDown;
    latchedRightDown_ = latchedRightDown_ || rightDown;
}

Pc98DirectionKeys Pc98HostInput::directionPanelKeys() const noexcept {
    // WIDDIRSL CHK_KEY_DIR reads timer-sampled axes and live KYONL/KYONR.
    return {sampledKeyboardDirectionX_, sampledKeyboardDirectionY_,
            keyboardLocatedButtons_.leftDown || keyboardLocatedButtons_.rightDown};
}

bool Pc98HostInput::directionPanelKeysReleased() const noexcept {
    const auto keys = directionPanelKeys();
    return keys.dx == 0 && keys.dy == 0 && !keys.camp;
}

void Pc98HostInput::clearMouseDirection() noexcept {
    previousMouseSampleX_ = mouseState_.x;
    previousMouseSampleY_ = mouseState_.y;
    mouseState_.directionX = 0;
    mouseState_.directionY = 0;
}

void Pc98HostInput::setMouseArea(int minX, int minY,
                                 int maxX, int maxY) noexcept {
    minX_ = minX;
    minY_ = minY;
    maxX_ = maxX;
    maxY_ = maxY;
    clampPosition();
}

void Pc98HostInput::setKeyboardMouseEnabled(bool enabled) noexcept {
    keyboardMouseEnabled_ = enabled;
    // V98KEYHLT clears KYDRX/Y and KYONL/R without changing KYTBLS.
    // Only a subsequent keyboard IRQ repopulates KEY_LOCATE state.
    keyboardDirectionX_ = keyboardDirectionY_ = 0;
    keyboardLocatedButtons_ = {};
    setKeyboardMouseButtons(false, false);
}

void Pc98HostInput::clampPosition() noexcept {
    // VMOUSE.MUSAREA and the mouse/keyboard tick compare the minimum first,
    // then the maximum. Keep that ordering for even inverted source ranges.
    if (mouseState_.x < minX_) mouseState_.x = minX_;
    if (mouseState_.x > maxX_) mouseState_.x = maxX_;
    if (mouseState_.y < minY_) mouseState_.y = minY_;
    if (mouseState_.y > maxY_) mouseState_.y = maxY_;
}

void Pc98HostInput::advanceSourceTick() noexcept {
    if (buttonDelayTimer_ > 0) --buttonDelayTimer_;
    if ((keyTable_[4] & 0x40U) != 0) buttonDelayTimer_ = 0;
    advanceKeyboardMouseIrq();
}

void Pc98HostInput::advanceKeyboardMouseIrq() noexcept {
    // VKYLC KEYMUS copies KYDRX/Y even when V98KEYMUS skips mouse emulation.
    sampledKeyboardDirectionX_ = keyboardDirectionX_;
    sampledKeyboardDirectionY_ = keyboardDirectionY_;
    if (!keyboardMouseEnabled_) return;

    if (movementSkipCount_ == 0) {
        movementSkipCount_ = 1;
    } else {
        movementSkipCount_ = 0;
        const int step = matrixDown(keyTable_, 0, 0x80) ? 16 : 8;
        mouseState_.x += keyboardDirectionX_ * step;
        mouseState_.y += keyboardDirectionY_ * step;
        clampPosition();
    }
    // V98KEYMUS updates MUSSTB on skipped ticks too; only the cursor read and
    // coordinate move are skipped on alternating source timer interrupts.
    updateKeyboardButtons();
}

Pc98MouseButtons Pc98HostInput::readDelayedMouseButtons() noexcept {
    return delayMouseButtons(
        Pc98MouseButtons{mouseState_.leftDown(), mouseState_.rightDown()});
}

Pc98MouseButtons Pc98HostInput::delayMouseButtons(
    Pc98MouseButtons raw) noexcept {
    if (!haveDelayedButtonInput_ || raw.leftDown != delayedButtonInput_.leftDown ||
        raw.rightDown != delayedButtonInput_.rightDown) {
        haveDelayedButtonInput_ = true;
        delayedButtonInput_ = raw;
        buttonDelayTimer_ = 60;
        return raw;
    }
    if (buttonDelayTimer_ != 0) return {};
    return raw;
}

Pc98MouseButtons Pc98HostInput::readLatchedMouseButtons() noexcept {
    const Pc98MouseButtons result{latchedLeftDown_, latchedRightDown_};
    // V98MUSSHT returns the old active-low mouse/mask snapshot, then captures
    // MBTNL/MBTNR and their current masks for the next snapshot. In active-high
    // host state this means a held button remains visible in the next sample.
    latchedLeftDown_ = mouseState_.leftDown();
    latchedRightDown_ = mouseState_.rightDown();
    return result;
}

Pc98KeyTenResult Pc98HostInput::readKeyTen() const noexcept {
    Pc98KeyTenResult result;
    for (std::size_t digit = 0; digit < std::size(kNumpadDigits); ++digit) {
        const auto& bit = kNumpadDigits[digit];
        if (matrixDown(keyTable_, bit.byte, bit.mask)) {
            result.number = static_cast<int>(digit);
            break;
        }
    }
    if (result.number < 0) {
        for (std::size_t digit = 0; digit < std::size(kTopDigits); ++digit) {
            const auto& bit = kTopDigits[digit];
            if (matrixDown(keyTable_, bit.byte, bit.mask)) {
                result.number = static_cast<int>(digit);
                break;
            }
        }
    }

    // V98KEYTEN's special-key priority is HELP, HOME, PLUS (either key), ESC.
    if (matrixDown(keyTable_, 15, 0x08)) result.special = 1;
    else if (matrixDown(keyTable_, 14, 0x08)) result.special = 2;
    else if (matrixDown(keyTable_, 9, 0x10) ||
             matrixDown(keyTable_, 6, 0x04)) result.special = 3;
    else if (matrixDown(keyTable_, 0, 0x01)) result.special = 4;
    return result;
}

Pc98KeyRetResult Pc98HostInput::readKeyReturn() const noexcept {
    Pc98KeyRetResult result;
    if (matrixDown(keyTable_, 12, 0x02)) result.returnKey = 1;
    else if (matrixDown(keyTable_, 14, 0x10) ||
             matrixDown(keyTable_, 10, 0x01)) result.returnKey = 2;

    if (matrixDown(keyTable_, 15, 0x08)) result.functionKey = 1;
    else if (matrixDown(keyTable_, 14, 0x08)) result.functionKey = 2;
    else if (matrixDown(keyTable_, 9, 0x10) ||
             matrixDown(keyTable_, 6, 0x04)) result.functionKey = 3;
    return result;
}

bool Pc98HostInput::keyTrigger() const noexcept {
    return std::any_of(keyTable_.begin(), keyTable_.end(),
                       [](std::uint8_t key) { return (key & 0x3fU) != 0U; });
}

} // namespace pm2
