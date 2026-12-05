#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace pm2 {

enum class Pc98HostKey : std::uint8_t {
    ArrowLeft,
    ArrowRight,
    ArrowUp,
    ArrowDown,
    Digit2,
    Digit4,
    Digit6,
    Digit8,
    Z,
    X,
    Space,
    Enter,
    PageUp,
    Insert,
    Escape,
    Tab,
    PageDown,
    Delete,
    LeftShift,
    RightShift,
    Digit0,
    Digit1,
    Digit3,
    Digit5,
    Digit7,
    Digit9,
    Numpad0,
    Numpad1,
    Numpad2,
    Numpad3,
    Numpad4,
    Numpad5,
    Numpad6,
    Numpad7,
    Numpad8,
    Numpad9,
    Home,
    Help,
    MainPlus,
    NumpadPlus,
    Stop,
    O,
    M,
    Y,
    F3,
    NumpadDivide,
    Count,
};

struct Pc98MouseState {
    int x{400};
    int y{250};
    bool keyboardLeftDown{};
    bool keyboardRightDown{};
    bool physicalLeftDown{};
    bool physicalRightDown{};
    int directionX{};
    int directionY{};

    [[nodiscard]] bool leftDown() const noexcept {
        return keyboardLeftDown || physicalLeftDown;
    }
    [[nodiscard]] bool rightDown() const noexcept {
        return keyboardRightDown || physicalRightDown;
    }
};

struct Pc98MouseButtons {
    bool leftDown{};
    bool rightDown{};
};

struct Pc98DirectionKeys {
    int dx{};
    int dy{};
    bool camp{};
};

struct Pc98KeyTenResult {
    int number{-1};
    // V98KEYTEN special code: 1=HELP, 2=HOME, 3=PLUS, 4=ESC; -1=none.
    int special{-1};
};

struct Pc98KeyRetResult {
    int returnKey{-1}; // 1=RETURN, 2=ZERO; -1=none.
    int functionKey{-1}; // 1=HELP, 2=HOME, 3=PLUS; -1=none.
};

// Host-side implementation of the PC-98 V98KEYMUS and common VMOUSE input
// contracts. The 16-byte matrix and timer cadence follow KOSO2/V98KEYBO.ASM,
// V98KYLC.ASM, V98MOUSE.ASM, and VMOUSE.ASM.
class Pc98HostInput {
public:
    static constexpr std::size_t keyCount =
        static_cast<std::size_t>(Pc98HostKey::Count);

    Pc98HostInput() = default;

    void setKeyPressed(Pc98HostKey key, bool pressed) noexcept;
    void clearKeys() noexcept;
    [[nodiscard]] bool hostKeyPressed(Pc98HostKey key) const noexcept {
        const auto i = static_cast<std::size_t>(key);
        return i < pressed_.size() && pressed_[i];
    }
    [[nodiscard]] Pc98MouseButtons hostPhysicalButtons() const noexcept {
        return {hostPhysicalLeftDown_, hostPhysicalRightDown_};
    }
    void startKeyboard() noexcept;
    void stopKeyboard() noexcept { keyboardScanningEnabled_ = false; }
    void setStopKeyEnabled(bool enabled) noexcept { stopKeyEnabled_ = enabled; }
    [[nodiscard]] bool stopKeyEnabled() const noexcept { return stopKeyEnabled_; }
    [[nodiscard]] bool keyboardScanningEnabled() const noexcept { return keyboardScanningEnabled_; }
    [[nodiscard]] bool stopKeyPressed() const noexcept {
        return (keyTable_[0] & 0x40U) != 0U;
    }
    [[nodiscard]] const std::array<std::uint8_t, 16>& keyTable() const noexcept {
        return keyTable_;
    }

    void setPhysicalMousePosition(int x, int y) noexcept;
    void startPhysicalMouse() noexcept;
    void stopPhysicalMouse() noexcept;
    void setMouseCoordinates(int x, int y) noexcept;
    void setPhysicalMouseButtons(bool leftDown, bool rightDown) noexcept;
    void setKeyboardMouseButtons(bool leftDown, bool rightDown) noexcept;
    void clearMouseDirection() noexcept;
    void setMouseArea(int minX, int minY, int maxX, int maxY) noexcept;
    void setKeyboardMouseEnabled(bool enabled) noexcept;
    void advanceSourceTick() noexcept;
    // VMOUSE MOUSE_BTN_DELAY uses VSYNC6, not a host elapsed-time deadline.
    std::uint16_t buttonDelayTimer() const noexcept { return buttonDelayTimer_; }
    void setButtonDelayTimer(std::uint16_t ticks) noexcept { buttonDelayTimer_ = ticks; }
    void advanceKeyboardMouseIrq() noexcept;

    [[nodiscard]] const Pc98MouseState& mouseState() const noexcept {
        return mouseState_;
    }
    [[nodiscard]] Pc98MouseButtons readDelayedMouseButtons() noexcept;
    [[nodiscard]] Pc98MouseButtons delayMouseButtons(
        Pc98MouseButtons sampled) noexcept;
    [[nodiscard]] Pc98MouseButtons readLatchedMouseButtons() noexcept;
    [[nodiscard]] Pc98KeyTenResult readKeyTen() const noexcept;
    [[nodiscard]] Pc98KeyRetResult readKeyReturn() const noexcept;
    [[nodiscard]] bool keyTrigger() const noexcept;
    // RPG direction panel waits on source keyboard direction/buttons,
    // independently of virtual mouse enablement.
    [[nodiscard]] Pc98DirectionKeys directionPanelKeys() const noexcept;
    [[nodiscard]] bool directionPanelKeysReleased() const noexcept;

private:
    void rebuildKeyTable() noexcept;
    void updateKeyboardLocate() noexcept;
    void updateKeyboardButtons() noexcept;
    void clampPosition() noexcept;

    std::array<bool, keyCount> pressed_{};
    std::array<std::uint8_t, 16> keyTable_{};
    // KEY_LOCATE IRQ state is distinct from the raw KYTBLS matrix.
    int keyboardDirectionX_{};
    int keyboardDirectionY_{};
    int sampledKeyboardDirectionX_{};
    int sampledKeyboardDirectionY_{};
    Pc98MouseButtons keyboardLocatedButtons_{};
    Pc98MouseState mouseState_{};
    int previousMouseSampleX_{400};
    int previousMouseSampleY_{250};
    int hostPhysicalX_{400};
    int hostPhysicalY_{250};
    bool hostPhysicalLeftDown_{};
    bool hostPhysicalRightDown_{};
    int minX_{};
    int minY_{};
    int maxX_{639};
    int maxY_{399};
    std::uint16_t buttonDelayTimer_{};
    Pc98MouseButtons delayedButtonInput_{};
    bool latchedLeftDown_{};
    bool latchedRightDown_{};
    std::uint8_t movementSkipCount_{};
    bool keyboardMouseEnabled_{true};
    bool physicalMouseEnabled_{true};
    bool keyboardScanningEnabled_{true};
    bool stopKeyEnabled_{};
    bool haveDelayedButtonInput_{};
};

} // namespace pm2
