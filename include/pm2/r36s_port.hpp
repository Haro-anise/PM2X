#pragma once

#include "pm2/pc98_host_input.hpp"
#include "pm2/presentation_input.hpp"
#include "pm2/sdl2_compat.hpp"
#include "pm2/sdl_pointer_coordinates.hpp"

#include <array>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>

namespace pm2 {

// Use the source compositor's viewport as the single authority for presentation.
inline bool r36sStretchSource(bool requested, const PresentationInputViewport& viewport) noexcept {
    return requested && viewport.x == 0 && viewport.y == 40 && viewport.width == 640 &&
           viewport.height == 400;
}
inline std::pair<int, int> r36sScreenToFrame(int x, int y, bool stretched,
                                             const PresentationInputViewport& viewport) noexcept {
    const auto pointer = sdl_logical_event_to_640x480(x, y);
    if (!pointer.inside_viewport)
        return {-1, -1};
    return {pointer.x, stretched ? viewport.y + pointer.y * viewport.height / 480 : pointer.y};
}
// ArkOS SDK SDL 2.0.10 predates SDL_RenderWindowToLogical (2.0.18).
// Reuse PM2X's common coordinate conversion with the default letterbox viewport.
inline Pm2WindowViewport r36sWindowViewport(int width, int height) noexcept {
    if (width <= 0 || height <= 0)
        return {};
    int contentWidth = width, contentHeight = height;
    if (static_cast<std::int64_t>(width) * 480 > static_cast<std::int64_t>(height) * 640)
        contentWidth = static_cast<int>(static_cast<std::int64_t>(height) * 640 / 480);
    else
        contentHeight = static_cast<int>(static_cast<std::int64_t>(width) * 480 / 640);
    return {(width - contentWidth) / 2, (height - contentHeight) / 2, contentWidth, contentHeight};
}
// Edges rejected by the source palette wait must not reappear from polling.
inline bool r36sDiscardPadEdge(bool pressed, bool blocked, bool& held, bool& discarded) noexcept {
    if (!pressed && discarded) {
        held = false;
        discarded = false;
        return true;
    }
    if (pressed && discarded)
        return true;
    if (pressed && blocked) {
        if (!held) {
            held = true;
            discarded = true;
        }
        return true;
    }
    return false;
}

// A physical button owns its mapped key until its actual UP. Multiple pad
// buttons may be mapped to the same PC-98 key without releasing each other.
class R36SHeldKeys {
  public:
    bool held(Pc98HostKey key) const noexcept {
        for (const auto& owner : owners_)
            if (owner && *owner == key)
                return true;
        return false;
    }
    std::optional<Pc98HostKey> key(int button) const noexcept {
        if (button < 0 || static_cast<std::size_t>(button) >= owners_.size())
            return {};
        return owners_[static_cast<std::size_t>(button)];
    }
    void set(int button, std::optional<Pc98HostKey> key) noexcept {
        if (button >= 0 && static_cast<std::size_t>(button) < owners_.size())
            owners_[static_cast<std::size_t>(button)] = key;
    }
    void clear() noexcept { owners_.fill(std::nullopt); }

  private:
    std::array<std::optional<Pc98HostKey>, SDL_CONTROLLER_BUTTON_MAX> owners_{};
};

// Only edge-driven navigation uses host autorepeat; the source keyboard and
// mouse keep their actual held levels and never receive synthetic releases.
struct R36SNavigationRepeat {
    using Clock = std::chrono::steady_clock;
    bool armed{};
    Clock::time_point next{};
    void press(Clock::time_point now) noexcept {
        armed = true;
        next = now + std::chrono::milliseconds(350);
    }
    void release() noexcept { armed = false; }
    bool poll(Clock::time_point now) noexcept {
        if (!armed || now < next)
            return false;
        next = now + std::chrono::milliseconds(90);
        return true;
    }
};

enum class R36SPortMode { Game, Settings, Keyboard, ExitConfirm, ResetConfirm };

struct R36SPortSettings {
    float mouseSensitivity{1.8F};
    int mouseDeadzone{9000};
    int volumePercent{100};
    bool stretch43{};
    bool debug{};
    std::string controllerMapping;
    std::array<std::optional<Pc98HostKey>, SDL_CONTROLLER_BUTTON_MAX> buttonKeys{};

    void setDefaults();
    bool loadOrCreate(const std::filesystem::path& path, std::string& error);
    bool save(const std::filesystem::path& path, std::string& error) const;
    bool usesDefaultControllerMapping() const noexcept;
    bool keyForButton(int button, Pc98HostKey& key) const noexcept;
};

struct R36SPortInputResult {
    bool consumed{};
    bool settingsChanged{};
    bool keyChanged{};
    bool keyDown{};
    bool quitRequested{};
    bool resetRequested{};
    Pc98HostKey key{Pc98HostKey::Enter};
};

class R36SPortOverlay {
  public:
    [[nodiscard]] R36SPortMode mode() const noexcept { return mode_; }
    [[nodiscard]] bool pausesGame() const noexcept {
        return mode_ == R36SPortMode::Settings || mode_ == R36SPortMode::ExitConfirm ||
               mode_ == R36SPortMode::ResetConfirm;
    }

    void openSettings() noexcept;
    void toggleKeyboard() noexcept;
    void openExitConfirm() noexcept;
    void openResetConfirm() noexcept;
    void resume() noexcept;
    void clearHeldVirtualKey() noexcept { virtualKeyHeld_ = false; }

    R36SPortInputResult handleButton(int button, bool pressed, R36SPortSettings& settings) noexcept;
    void draw(SDL_Renderer* renderer, const R36SPortSettings& settings) const noexcept;

  private:
    void adjustSetting(int direction, R36SPortSettings& settings,
                       R36SPortInputResult& result) noexcept;
    void activate(R36SPortSettings& settings, R36SPortInputResult& result) noexcept;

    R36SPortMode mode_{R36SPortMode::Game};
    int menuSelection_{};
    int exitSelection_{1}; // No is the safe default.
    R36SPortMode exitReturnMode_{R36SPortMode::Settings};
    int keyboardSelection_{};
    bool virtualKeyHeld_{};
    Pc98HostKey virtualKey_{Pc98HostKey::Enter};
};

} // namespace pm2
