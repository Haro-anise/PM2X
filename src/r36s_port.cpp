#include "pm2/r36s_port.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string_view>
#include <system_error>

namespace pm2 {
namespace {

constexpr std::string_view kDefaultControllerMapping =
    "1900bb3e4b4800000011000000010000,GO-Super Gamepad,"
    "a:b1,b:b0,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,"
    "lefttrigger:b6,righttrigger:b7,dpup:b8,dpdown:b9,dpleft:b10,"
    "dpright:b11,back:b12,start:b13,guide:b14,leftstick:b15,"
    "rightstick:b16,leftx:a0,lefty:a1,rightx:a2,righty:a3,platform:Linux,";

struct ButtonSetting {
    int button;
    const char* name;
};

constexpr ButtonSetting kButtonSettings[] = {
    {SDL_CONTROLLER_BUTTON_A, "button_a"},
    {SDL_CONTROLLER_BUTTON_B, "button_b"},
    {SDL_CONTROLLER_BUTTON_X, "button_x"},
    {SDL_CONTROLLER_BUTTON_Y, "button_y"},
    {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, "button_l1"},
    {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, "button_r1"},
    {SDL_CONTROLLER_BUTTON_DPAD_UP, "button_up"},
    {SDL_CONTROLLER_BUTTON_DPAD_DOWN, "button_down"},
    {SDL_CONTROLLER_BUTTON_DPAD_LEFT, "button_left"},
    {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, "button_right"},
    {SDL_CONTROLLER_BUTTON_LEFTSTICK, "button_l3"},
    {SDL_CONTROLLER_BUTTON_RIGHTSTICK, "button_r3"},
};

std::string trim(std::string value) {
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    const auto first = std::find_if(value.begin(), value.end(), notSpace);
    const auto last = std::find_if(value.rbegin(), value.rend(), notSpace).base();
    if (first >= last)
        return {};
    return std::string(first, last);
}

bool parseBool(std::string_view value, bool& out) {
    if (value == "1" || value == "true" || value == "on") {
        out = true;
        return true;
    }
    if (value == "0" || value == "false" || value == "off") {
        out = false;
        return true;
    }
    return false;
}

std::optional<Pc98HostKey> parseHostKey(std::string_view value) {
    if (value == "none")
        return std::nullopt;
    if (value == "left")
        return Pc98HostKey::ArrowLeft;
    if (value == "right")
        return Pc98HostKey::ArrowRight;
    if (value == "up")
        return Pc98HostKey::ArrowUp;
    if (value == "down")
        return Pc98HostKey::ArrowDown;
    if (value == "0")
        return Pc98HostKey::Digit0;
    if (value == "1")
        return Pc98HostKey::Digit1;
    if (value == "2")
        return Pc98HostKey::Digit2;
    if (value == "3")
        return Pc98HostKey::Digit3;
    if (value == "4")
        return Pc98HostKey::Digit4;
    if (value == "5")
        return Pc98HostKey::Digit5;
    if (value == "6")
        return Pc98HostKey::Digit6;
    if (value == "7")
        return Pc98HostKey::Digit7;
    if (value == "8")
        return Pc98HostKey::Digit8;
    if (value == "9")
        return Pc98HostKey::Digit9;
    if (value == "kp0")
        return Pc98HostKey::Numpad0;
    if (value == "kp1")
        return Pc98HostKey::Numpad1;
    if (value == "kp2")
        return Pc98HostKey::Numpad2;
    if (value == "kp3")
        return Pc98HostKey::Numpad3;
    if (value == "kp4")
        return Pc98HostKey::Numpad4;
    if (value == "kp5")
        return Pc98HostKey::Numpad5;
    if (value == "kp6")
        return Pc98HostKey::Numpad6;
    if (value == "kp7")
        return Pc98HostKey::Numpad7;
    if (value == "kp8")
        return Pc98HostKey::Numpad8;
    if (value == "kp9")
        return Pc98HostKey::Numpad9;
    if (value == "z")
        return Pc98HostKey::Z;
    if (value == "x")
        return Pc98HostKey::X;
    if (value == "space")
        return Pc98HostKey::Space;
    if (value == "enter")
        return Pc98HostKey::Enter;
    if (value == "pageup")
        return Pc98HostKey::PageUp;
    if (value == "insert")
        return Pc98HostKey::Insert;
    if (value == "escape")
        return Pc98HostKey::Escape;
    if (value == "tab")
        return Pc98HostKey::Tab;
    if (value == "pagedown")
        return Pc98HostKey::PageDown;
    if (value == "delete")
        return Pc98HostKey::Delete;
    if (value == "lshift")
        return Pc98HostKey::LeftShift;
    if (value == "rshift")
        return Pc98HostKey::RightShift;
    if (value == "home")
        return Pc98HostKey::Home;
    if (value == "help")
        return Pc98HostKey::Help;
    if (value == "plus")
        return Pc98HostKey::MainPlus;
    if (value == "kpplus")
        return Pc98HostKey::NumpadPlus;
    if (value == "stop")
        return Pc98HostKey::Stop;
    if (value == "o")
        return Pc98HostKey::O;
    if (value == "m")
        return Pc98HostKey::M;
    if (value == "y")
        return Pc98HostKey::Y;
    if (value == "f3")
        return Pc98HostKey::F3;
    if (value == "kpdivide")
        return Pc98HostKey::NumpadDivide;
    return std::nullopt;
}

std::string_view hostKeyName(const std::optional<Pc98HostKey>& key) {
    if (!key)
        return "none";
    switch (*key) {
    case Pc98HostKey::ArrowLeft:
        return "left";
    case Pc98HostKey::ArrowRight:
        return "right";
    case Pc98HostKey::ArrowUp:
        return "up";
    case Pc98HostKey::ArrowDown:
        return "down";
    case Pc98HostKey::Digit0:
        return "0";
    case Pc98HostKey::Digit1:
        return "1";
    case Pc98HostKey::Digit2:
        return "2";
    case Pc98HostKey::Digit3:
        return "3";
    case Pc98HostKey::Digit4:
        return "4";
    case Pc98HostKey::Digit5:
        return "5";
    case Pc98HostKey::Digit6:
        return "6";
    case Pc98HostKey::Digit7:
        return "7";
    case Pc98HostKey::Digit8:
        return "8";
    case Pc98HostKey::Digit9:
        return "9";
    case Pc98HostKey::Numpad0:
        return "kp0";
    case Pc98HostKey::Numpad1:
        return "kp1";
    case Pc98HostKey::Numpad2:
        return "kp2";
    case Pc98HostKey::Numpad3:
        return "kp3";
    case Pc98HostKey::Numpad4:
        return "kp4";
    case Pc98HostKey::Numpad5:
        return "kp5";
    case Pc98HostKey::Numpad6:
        return "kp6";
    case Pc98HostKey::Numpad7:
        return "kp7";
    case Pc98HostKey::Numpad8:
        return "kp8";
    case Pc98HostKey::Numpad9:
        return "kp9";
    case Pc98HostKey::Z:
        return "z";
    case Pc98HostKey::X:
        return "x";
    case Pc98HostKey::Space:
        return "space";
    case Pc98HostKey::Enter:
        return "enter";
    case Pc98HostKey::PageUp:
        return "pageup";
    case Pc98HostKey::Insert:
        return "insert";
    case Pc98HostKey::Escape:
        return "escape";
    case Pc98HostKey::Tab:
        return "tab";
    case Pc98HostKey::PageDown:
        return "pagedown";
    case Pc98HostKey::Delete:
        return "delete";
    case Pc98HostKey::LeftShift:
        return "lshift";
    case Pc98HostKey::RightShift:
        return "rshift";
    case Pc98HostKey::Home:
        return "home";
    case Pc98HostKey::Help:
        return "help";
    case Pc98HostKey::MainPlus:
        return "plus";
    case Pc98HostKey::NumpadPlus:
        return "kpplus";
    case Pc98HostKey::Stop:
        return "stop";
    case Pc98HostKey::O:
        return "o";
    case Pc98HostKey::M:
        return "m";
    case Pc98HostKey::Y:
        return "y";
    case Pc98HostKey::F3:
        return "f3";
    case Pc98HostKey::NumpadDivide:
        return "kpdivide";
    case Pc98HostKey::Count:
        break;
    }
    return "none";
}

struct KeyboardKey {
    const char* label;
    Pc98HostKey key;
};

constexpr KeyboardKey kKeyboardKeys[] = {
    {"LEFT", Pc98HostKey::ArrowLeft},
    {"RIGHT", Pc98HostKey::ArrowRight},
    {"UP", Pc98HostKey::ArrowUp},
    {"DOWN", Pc98HostKey::ArrowDown},
    {"0", Pc98HostKey::Digit0},
    {"1", Pc98HostKey::Digit1},
    {"2", Pc98HostKey::Digit2},
    {"3", Pc98HostKey::Digit3},
    {"4", Pc98HostKey::Digit4},
    {"5", Pc98HostKey::Digit5},
    {"6", Pc98HostKey::Digit6},
    {"7", Pc98HostKey::Digit7},
    {"8", Pc98HostKey::Digit8},
    {"9", Pc98HostKey::Digit9},
    {"KP0", Pc98HostKey::Numpad0},
    {"KP1", Pc98HostKey::Numpad1},
    {"KP2", Pc98HostKey::Numpad2},
    {"KP3", Pc98HostKey::Numpad3},
    {"KP4", Pc98HostKey::Numpad4},
    {"KP5", Pc98HostKey::Numpad5},
    {"KP6", Pc98HostKey::Numpad6},
    {"KP7", Pc98HostKey::Numpad7},
    {"KP8", Pc98HostKey::Numpad8},
    {"KP9", Pc98HostKey::Numpad9},
    {"Z", Pc98HostKey::Z},
    {"X", Pc98HostKey::X},
    {"SPACE", Pc98HostKey::Space},
    {"ENTER", Pc98HostKey::Enter},
    {"ESC", Pc98HostKey::Escape},
    {"PGUP", Pc98HostKey::PageUp},
    {"INSERT", Pc98HostKey::Insert},
    {"TAB", Pc98HostKey::Tab},
    {"PGDN", Pc98HostKey::PageDown},
    {"DELETE", Pc98HostKey::Delete},
    {"HOME", Pc98HostKey::Home},
    {"HELP", Pc98HostKey::Help},
    {"PLUS", Pc98HostKey::MainPlus},
    {"KP+", Pc98HostKey::NumpadPlus},
    {"STOP", Pc98HostKey::Stop},
    {"O", Pc98HostKey::O},
    {"M", Pc98HostKey::M},
    {"Y", Pc98HostKey::Y},
    {"F3", Pc98HostKey::F3},
    {"KP/", Pc98HostKey::NumpadDivide},
    {"LSHIFT", Pc98HostKey::LeftShift},
    {"RSHIFT", Pc98HostKey::RightShift},
};

struct Glyph {
    char letter;
    std::array<unsigned char, 7> rows;
};

constexpr Glyph kFont[] = {
    {'A', {14, 17, 17, 31, 17, 17, 17}}, {'B', {30, 17, 17, 30, 17, 17, 30}},
    {'C', {14, 17, 16, 16, 16, 17, 14}}, {'D', {30, 17, 17, 17, 17, 17, 30}},
    {'E', {31, 16, 16, 30, 16, 16, 31}}, {'F', {31, 16, 16, 30, 16, 16, 16}},
    {'G', {14, 17, 16, 23, 17, 17, 15}}, {'H', {17, 17, 17, 31, 17, 17, 17}},
    {'I', {14, 4, 4, 4, 4, 4, 14}},      {'J', {7, 2, 2, 2, 18, 18, 12}},
    {'K', {17, 18, 20, 24, 20, 18, 17}}, {'L', {16, 16, 16, 16, 16, 16, 31}},
    {'M', {17, 27, 21, 21, 17, 17, 17}}, {'N', {17, 25, 25, 21, 19, 19, 17}},
    {'O', {14, 17, 17, 17, 17, 17, 14}}, {'P', {30, 17, 17, 30, 16, 16, 16}},
    {'Q', {14, 17, 17, 17, 21, 18, 13}}, {'R', {30, 17, 17, 30, 20, 18, 17}},
    {'S', {15, 16, 16, 14, 1, 1, 30}},   {'T', {31, 4, 4, 4, 4, 4, 4}},
    {'U', {17, 17, 17, 17, 17, 17, 14}}, {'V', {17, 17, 17, 17, 17, 10, 4}},
    {'W', {17, 17, 17, 21, 21, 21, 10}}, {'X', {17, 17, 10, 4, 10, 17, 17}},
    {'Y', {17, 17, 10, 4, 4, 4, 4}},     {'Z', {31, 1, 2, 4, 8, 16, 31}},
    {'0', {14, 17, 19, 21, 25, 17, 14}}, {'1', {4, 12, 4, 4, 4, 4, 14}},
    {'2', {14, 17, 1, 2, 4, 8, 31}},     {'3', {30, 1, 1, 14, 1, 1, 30}},
    {'4', {2, 6, 10, 18, 31, 2, 2}},     {'5', {31, 16, 16, 30, 1, 1, 30}},
    {'6', {14, 16, 16, 30, 17, 17, 14}}, {'7', {31, 1, 2, 4, 8, 8, 8}},
    {'8', {14, 17, 17, 14, 17, 17, 14}}, {'9', {14, 17, 17, 15, 1, 1, 14}},
    {'-', {0, 0, 0, 31, 0, 0, 0}},       {':', {0, 4, 4, 0, 4, 4, 0}},
    {'/', {1, 2, 2, 4, 8, 8, 16}},       {'+', {0, 4, 4, 31, 4, 4, 0}},
    {'%', {17, 2, 4, 8, 17, 0, 0}},      {'.', {0, 0, 0, 0, 0, 12, 12}},
    {':', {0, 0, 4, 0, 4, 0, 0}},       {'?', {14, 17, 1, 2, 4, 0, 4}},
    {'>', {16, 8, 4, 2, 4, 8, 16}},      {' ', {0, 0, 0, 0, 0, 0, 0}},
};

std::array<unsigned char, 7> glyphRows(char letter) {
    const auto upper = static_cast<char>(std::toupper(static_cast<unsigned char>(letter)));
    for (const auto& glyph : kFont)
        if (glyph.letter == upper)
            return glyph.rows;
    return {};
}

void setColor(SDL_Renderer* renderer, Uint8 r, Uint8 g, Uint8 b) {
    (void)SDL_SetRenderDrawColor(renderer, r, g, b, 255);
}

void fillRect(SDL_Renderer* renderer, int x, int y, int w, int h, Uint8 r, Uint8 g, Uint8 b) {
    setColor(renderer, r, g, b);
    const SDL_Rect rect{x, y, w, h};
    (void)SDL_RenderFillRect(renderer, &rect);
}

void outlineRect(SDL_Renderer* renderer, int x, int y, int w, int h, Uint8 r, Uint8 g, Uint8 b) {
    setColor(renderer, r, g, b);
    const SDL_Rect rect{x, y, w, h};
    (void)SDL_RenderDrawRect(renderer, &rect);
}

void drawText(SDL_Renderer* renderer, int x, int y, std::string_view text, Uint8 r = 238,
              Uint8 g = 242, Uint8 b = 248, int scale = 1) {
    setColor(renderer, r, g, b);
    int cursor = x;
    for (const char ch : text) {
        const auto rows = glyphRows(ch);
        for (int row = 0; row < 7; ++row) {
            for (int col = 0; col < 5; ++col) {
                if ((rows[static_cast<std::size_t>(row)] & (1U << (4 - col))) == 0U)
                    continue;
                const SDL_Rect pixel{cursor + col * scale, y + row * scale, scale, scale};
                (void)SDL_RenderFillRect(renderer, &pixel);
            }
        }
        cursor += 6 * scale;
    }
}

struct UiLabel {
    std::string_view text;
    int w;
    int h = 14;
    constexpr explicit UiLabel(std::string_view value)
        : text(value), w(static_cast<int>(value.size()) * 12) {}
};
constexpr UiLabel kResetTitle{"RESTART GAME"};
constexpr UiLabel kExitTitle{"EXIT GAME"};
constexpr UiLabel kResetPrompt{"RESTART THE GAME?"};
constexpr UiLabel kExitPrompt{"EXIT TO PORTMASTER?"};
constexpr UiLabel kYes{"YES"};
constexpr UiLabel kNo{"NO"};
constexpr UiLabel kExitFooter{"A SELECT   B BACK"};
constexpr UiLabel kTitle{"PM2X SETTINGS"};
constexpr UiLabel kResume{"RESUME"};
constexpr UiLabel kVolume{"VOLUME"};
constexpr UiLabel kMouse{"CURSOR SPEED"};
constexpr UiLabel kScreen{"ASPECT RATIO"};
constexpr UiLabel kDebug{"DEBUG LOG"};
constexpr UiLabel kReset{"RESTART"};
constexpr UiLabel kExit{"EXIT"};
constexpr UiLabel kStretchScreen{"4:3"};
constexpr UiLabel kSourceScreen{"ORIGINAL"};
constexpr UiLabel kOn{"ON"};
constexpr UiLabel kOff{"OFF"};
constexpr UiLabel kFooter{"A SELECT   B RESUME"};

struct UiColor {
    Uint8 r, g, b;
};
constexpr UiColor kPanel{245, 247, 250}, kHeader{46, 72, 111}, kBorder{34, 43, 64},
    kInk{35, 45, 61}, kMutedInk{91, 105, 123}, kSelected{43, 100, 176}, kWhite{255, 255, 255},
    kButton{219, 225, 234}, kRule{205, 212, 222}, kShadow{22, 27, 39};
void uiRect(SDL_Renderer* renderer, int x, int y, int w, int h, UiColor color) {
    fillRect(renderer, x, y, w, h, color.r, color.g, color.b);
}
void uiLabel(SDL_Renderer* renderer, int x, int y, const UiLabel& label, UiColor ink, UiColor) {
    drawText(renderer, x, y, label.text, ink.r, ink.g, ink.b, 2);
}
void centerLabel(SDL_Renderer* renderer, int x, int y, int w, int h, const UiLabel& label,
                 UiColor ink, UiColor paper) {
    uiLabel(renderer, x + (w - label.w) / 2, y + (h - label.h) / 2, label, ink, paper);
}
void uiPanel(SDL_Renderer* renderer, int x, int y, int w, int h, const UiLabel& title) {
    uiRect(renderer, x + 4, y + 6, w, h, kShadow);
    uiRect(renderer, x - 2, y - 2, w + 4, h + 4, kBorder);
    uiRect(renderer, x, y, w, h, kPanel);
    uiRect(renderer, x, y, w, 44, kHeader);
    uiLabel(renderer, x + 20, y + (44 - title.h) / 2, title, kWhite, kHeader);
}

} // namespace

void R36SPortSettings::setDefaults() {
    mouseSensitivity = 1.8F;
    mouseDeadzone = 9000;
    volumePercent = 100;
    stretch43 = false;
    debug = false;
    controllerMapping = std::string(kDefaultControllerMapping);
    buttonKeys.fill(std::nullopt);
    const auto bind = [this](int button, Pc98HostKey key) {
        if (button >= 0 && button < static_cast<int>(buttonKeys.size()))
            buttonKeys[static_cast<std::size_t>(button)] = key;
    };
    bind(SDL_CONTROLLER_BUTTON_A, Pc98HostKey::Enter);
    bind(SDL_CONTROLLER_BUTTON_B, Pc98HostKey::Escape);
    bind(SDL_CONTROLLER_BUTTON_X, Pc98HostKey::F3);
    bind(SDL_CONTROLLER_BUTTON_LEFTSTICK, Pc98HostKey::MainPlus);
    bind(SDL_CONTROLLER_BUTTON_Y, Pc98HostKey::Space);
    bind(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, Pc98HostKey::PageUp);
    bind(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, Pc98HostKey::PageDown);
    bind(SDL_CONTROLLER_BUTTON_DPAD_UP, Pc98HostKey::ArrowUp);
    bind(SDL_CONTROLLER_BUTTON_DPAD_DOWN, Pc98HostKey::ArrowDown);
    bind(SDL_CONTROLLER_BUTTON_DPAD_LEFT, Pc98HostKey::ArrowLeft);
    bind(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, Pc98HostKey::ArrowRight);
}

bool R36SPortSettings::loadOrCreate(const std::filesystem::path& path, std::string& error) {
    setDefaults();
    std::error_code fsError;
    if (!std::filesystem::exists(path, fsError)) {
        if (fsError) {
            error = fsError.message();
            return false;
        }
        return save(path, error);
    }
    std::ifstream input(path);
    if (!input) {
        error = "could not read " + path.string();
        return false;
    }
    std::string line;
    std::size_t lineNumber = 0;
    bool mappingV2 = false;
    try {
        while (std::getline(input, line)) {
            ++lineNumber;
            const auto comment = line.find('#');
            if (comment != std::string::npos)
                line.resize(comment);
            line = trim(std::move(line));
            if (line.empty())
                continue;
            const auto split = line.find('=');
            if (split == std::string::npos)
                continue;
            const auto name = trim(line.substr(0, split));
            const auto value = trim(line.substr(split + 1));
            if (name == "mapping_version")
                mappingV2 = value == "2";
            else if (name == "mouse_sensitivity")
                mouseSensitivity = std::stof(value);
            else if (name == "mouse_deadzone")
                mouseDeadzone = std::stoi(value);
            else if (name == "volume")
                volumePercent = std::stoi(value);
            // Audio mode is selected by the game, including for legacy configs.
            else if (name == "audio_mode")
                continue;
            else if (name == "screen")
                stretch43 = value == "4:3";
            else if (name == "debug")
                (void)parseBool(value, debug);
            else if (name == "controller_mapping")
                controllerMapping = value;
            else {
                for (const auto& setting : kButtonSettings) {
                    if (name != setting.name)
                        continue;
                    auto key = parseHostKey(value);
                    if (value != "none" && !key) {
                        error = "unknown host key on line " + std::to_string(lineNumber);
                        return false;
                    }
                    buttonKeys[static_cast<std::size_t>(setting.button)] = key;
                    break;
                }
            }
        }
    } catch (const std::exception& ex) {
        error = "invalid setting on line " + std::to_string(lineNumber) + ": " + ex.what();
        return false;
    }
    // Legacy configurations shipped L3 unbound. Preserve custom non-empty
    // bindings, and allow explicit unbinding in version 2 configurations.
    if (!mappingV2 && !buttonKeys[SDL_CONTROLLER_BUTTON_LEFTSTICK])
        buttonKeys[SDL_CONTROLLER_BUTTON_LEFTSTICK] = Pc98HostKey::MainPlus;
    if (!std::isfinite(mouseSensitivity)) {
        error = "mouse_sensitivity must be finite";
        return false;
    }
    mouseSensitivity = std::clamp(mouseSensitivity, 0.5F, 4.0F);
    mouseDeadzone = std::clamp(mouseDeadzone, 0, 24000);
    volumePercent = std::clamp(volumePercent, 0, 100);
    error.clear();
    return true;
}

bool R36SPortSettings::save(const std::filesystem::path& path, std::string& error) const {
    std::error_code fsError;
    std::filesystem::create_directories(path.parent_path(), fsError);
    if (fsError) {
        error = fsError.message();
        return false;
    }
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output) {
            error = "could not write " + temporary.string();
            return false;
        }
        output << "# PM2X R36S platform settings\n"
               << "mapping_version=2\n"
               << "volume=" << std::clamp(volumePercent, 0, 100) << '\n'
               << "mouse_sensitivity=" << mouseSensitivity << '\n'
               << "mouse_deadzone=" << std::clamp(mouseDeadzone, 0, 24000) << '\n'
               << "screen=" << (stretch43 ? "4:3" : "pc98") << '\n'
               << "debug=" << (debug ? "on" : "off") << '\n'
               << "controller_mapping=" << controllerMapping << '\n';
        for (const auto& setting : kButtonSettings) {
            output << setting.name << '='
                   << hostKeyName(buttonKeys[static_cast<std::size_t>(setting.button)]) << '\n';
        }
        output.flush();
        if (!output) {
            error = "could not finish writing " + temporary.string();
            return false;
        }
    }
    std::filesystem::rename(temporary, path, fsError);
    if (fsError) {
        std::filesystem::remove(temporary);
        error = fsError.message();
        return false;
    }
    error.clear();
    return true;
}

bool R36SPortSettings::usesDefaultControllerMapping() const noexcept {
    return controllerMapping == kDefaultControllerMapping;
}

bool R36SPortSettings::keyForButton(int button, Pc98HostKey& key) const noexcept {
    if (button < 0 || button >= static_cast<int>(buttonKeys.size()))
        return false;
    const auto& configured = buttonKeys[static_cast<std::size_t>(button)];
    if (!configured)
        return false;
    key = *configured;
    return true;
}

void R36SPortOverlay::openSettings() noexcept { mode_ = R36SPortMode::Settings; }

void R36SPortOverlay::toggleKeyboard() noexcept {
    mode_ = mode_ == R36SPortMode::Keyboard ? R36SPortMode::Game : R36SPortMode::Keyboard;
    virtualKeyHeld_ = false;
}

void R36SPortOverlay::openExitConfirm() noexcept {
    if (mode_ == R36SPortMode::ExitConfirm || mode_ == R36SPortMode::ResetConfirm)
        return;
    exitReturnMode_ = mode_;
    exitSelection_ = 1;
    mode_ = R36SPortMode::ExitConfirm;
}

void R36SPortOverlay::openResetConfirm() noexcept {
    exitReturnMode_ = mode_;
    exitSelection_ = 1;
    mode_ = R36SPortMode::ResetConfirm;
}

void R36SPortOverlay::resume() noexcept {
    mode_ = R36SPortMode::Game;
    virtualKeyHeld_ = false;
}

void R36SPortOverlay::adjustSetting(int direction, R36SPortSettings& settings,
                                    R36SPortInputResult& result) noexcept {
    if (direction == 0)
        return;
    switch (menuSelection_) {
    case 1:
        settings.volumePercent = std::clamp(settings.volumePercent + direction * 5, 0, 100);
        result.settingsChanged = true;
        break;
    case 2:
        settings.mouseSensitivity = std::clamp(
            settings.mouseSensitivity + static_cast<float>(direction) * 0.1F, 0.5F, 4.0F);
        settings.mouseSensitivity = std::round(settings.mouseSensitivity * 10.0F) / 10.0F;
        result.settingsChanged = true;
        break;
    case 3:
        settings.stretch43 = !settings.stretch43;
        result.settingsChanged = true;
        break;
    case 4:
        settings.debug = !settings.debug;
        result.settingsChanged = true;
        break;
    default:
        break;
    }
}

void R36SPortOverlay::activate(R36SPortSettings& settings, R36SPortInputResult& result) noexcept {
    if (menuSelection_ == 0) {
        resume();
        return;
    }
    if (menuSelection_ == 5) {
        openResetConfirm();
        return;
    }
    if (menuSelection_ == 6) {
        openExitConfirm();
        return;
    }
    adjustSetting(1, settings, result);
}

R36SPortInputResult R36SPortOverlay::handleButton(int button, bool pressed,
                                                  R36SPortSettings& settings) noexcept {
    R36SPortInputResult result;
    if (mode_ == R36SPortMode::Game)
        return result;
    result.consumed = true;

    if (mode_ == R36SPortMode::Settings) {
        if (!pressed)
            return result;
        switch (button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            menuSelection_ = (menuSelection_ + 6) % 7;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            menuSelection_ = (menuSelection_ + 1) % 7;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            adjustSetting(-1, settings, result);
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            adjustSetting(1, settings, result);
            break;
        case SDL_CONTROLLER_BUTTON_A:
            activate(settings, result);
            break;
        case SDL_CONTROLLER_BUTTON_B:
        case SDL_CONTROLLER_BUTTON_START:
            resume();
            break;
        default:
            break;
        }
        return result;
    }

    if (mode_ == R36SPortMode::ExitConfirm || mode_ == R36SPortMode::ResetConfirm) {
        if (!pressed)
            return result;
        switch (button) {
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            exitSelection_ = 0;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            exitSelection_ = 1;
            break;
        case SDL_CONTROLLER_BUTTON_A:
            if (exitSelection_ == 0) {
                if (mode_ == R36SPortMode::ResetConfirm)
                    result.resetRequested = true;
                else
                    result.quitRequested = true;
            } else
                mode_ = exitReturnMode_;
            break;
        case SDL_CONTROLLER_BUTTON_B:
        case SDL_CONTROLLER_BUTTON_START:
            mode_ = exitReturnMode_;
            break;
        default:
            break;
        }
        return result;
    }

    if (mode_ == R36SPortMode::Keyboard) {
        if (button == SDL_CONTROLLER_BUTTON_A) {
            if (pressed && !virtualKeyHeld_) {
                virtualKeyHeld_ = true;
                const auto index = std::clamp(keyboardSelection_, 0,
                                              static_cast<int>(std::size(kKeyboardKeys)) - 1);
                virtualKey_ = kKeyboardKeys[static_cast<std::size_t>(index)].key;
                result.keyChanged = true;
                result.keyDown = true;
                result.key = virtualKey_;
            } else if (!pressed && virtualKeyHeld_) {
                virtualKeyHeld_ = false;
                result.keyChanged = true;
                result.keyDown = false;
                result.key = virtualKey_;
            }
            return result;
        }
        if (!pressed)
            return result;
        if (button == SDL_CONTROLLER_BUTTON_DPAD_LEFT)
            keyboardSelection_ =
                (keyboardSelection_ + static_cast<int>(std::size(kKeyboardKeys)) - 1) %
                static_cast<int>(std::size(kKeyboardKeys));
        else if (button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
            keyboardSelection_ =
                (keyboardSelection_ + 1) % static_cast<int>(std::size(kKeyboardKeys));
        else if (button == SDL_CONTROLLER_BUTTON_DPAD_UP)
            keyboardSelection_ =
                (keyboardSelection_ + static_cast<int>(std::size(kKeyboardKeys)) - 6) %
                static_cast<int>(std::size(kKeyboardKeys));
        else if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN)
            keyboardSelection_ =
                (keyboardSelection_ + 6) % static_cast<int>(std::size(kKeyboardKeys));
        else if (button == SDL_CONTROLLER_BUTTON_B || button == SDL_CONTROLLER_BUTTON_BACK)
            resume();
        else if (button == SDL_CONTROLLER_BUTTON_START)
            openSettings();
        return result;
    }
    return result;
}

void R36SPortOverlay::draw(SDL_Renderer* renderer,
                           const R36SPortSettings& settings) const noexcept {
    if (renderer == nullptr || mode_ == R36SPortMode::Game)
        return;
    if (mode_ == R36SPortMode::Keyboard) {
        fillRect(renderer, 22, 52, 596, 380, 14, 20, 32);
        outlineRect(renderer, 22, 52, 596, 380, 105, 153, 207);
        drawText(renderer, 40, 64, "PC-98 KEYBOARD", 246, 248, 250, 2);
        constexpr int left = 38, top = 88, cellW = 94, cellH = 40;
        for (std::size_t i = 0; i < std::size(kKeyboardKeys); ++i) {
            const int row = static_cast<int>(i / 6U);
            const int column = static_cast<int>(i % 6U);
            const int x = left + column * cellW;
            const int y = top + row * cellH;
            if (static_cast<int>(i) == keyboardSelection_)
                fillRect(renderer, x, y, cellW - 3, cellH - 3, 36, 82, 128);
            else
                fillRect(renderer, x, y, cellW - 3, cellH - 3, 31, 42, 58);
            const std::string_view label{kKeyboardKeys[i].label};
            const int textWidth = static_cast<int>(label.size()) * 6;
            drawText(renderer, x + std::max(4, (cellW - 3 - textWidth) / 2), y + 15, label, 242,
                     245, 249);
        }
        drawText(renderer, 40, 414, "ARROWS MOVE  A HOLD KEY  B CLOSE", 196, 205, 218);
        return;
    }

    if (mode_ == R36SPortMode::ExitConfirm || mode_ == R36SPortMode::ResetConfirm) {
        const bool reset = mode_ == R36SPortMode::ResetConfirm;
        // Same light modal and blue focused button convention as PM2WIN.
        constexpr int x = 104, y = 142, w = 432, h = 196;
        uiPanel(renderer, x, y, w, h, reset ? kResetTitle : kExitTitle);
        centerLabel(renderer, x, y + 48, w, 54, reset ? kResetPrompt : kExitPrompt, kInk, kPanel);
        constexpr int buttonW = 132, buttonH = 40, gap = 16;
        constexpr int buttonX = (640 - 2 * buttonW - gap) / 2, buttonY = y + 108;
        for (int i = 0; i < 2; ++i) {
            const bool selected = exitSelection_ == i;
            const auto bg = selected ? kSelected : kButton;
            const int bx = buttonX + i * (buttonW + gap);
            uiRect(renderer, bx, buttonY, buttonW, buttonH, bg);
            centerLabel(renderer, bx, buttonY, buttonW, buttonH, i == 0 ? kYes : kNo,
                        selected ? kWhite : kInk, bg);
        }
        centerLabel(renderer, x, y + 156, w, 34, kExitFooter, kMutedInk, kPanel);
        return;
    }

    constexpr int x = 80, y = 54, w = 480, h = 372;
    constexpr int rowX = x + 10, rowW = w - 20, rowH = 38, rowTop = y + 52;
    uiPanel(renderer, x, y, w, h, kTitle);
    const std::array<const UiLabel*, 7> rows{&kResume, &kVolume, &kMouse, &kScreen,
                                             &kDebug,  &kReset,  &kExit};
    char volumeText[8]{};
    char speedText[8]{};
    std::snprintf(volumeText, sizeof(volumeText), "%d%%", settings.volumePercent);
    std::snprintf(speedText, sizeof(speedText), "%.1f", settings.mouseSensitivity);
    const UiLabel volume{volumeText}, speed{speedText};
    const std::array<const UiLabel*, 7> values{nullptr,
                                               &volume,
                                               &speed,
                                               settings.stretch43 ? &kStretchScreen
                                                                  : &kSourceScreen,
                                               settings.debug ? &kOn : &kOff,
                                               nullptr,
                                               nullptr};
    for (int i = 0; i < 7; ++i) {
        const int ry = rowTop + i * rowH;
        const bool selected = i == menuSelection_;
        const auto bg = selected ? kSelected : kPanel;
        const auto fg = selected ? kWhite : kInk;
        if (selected)
            uiRect(renderer, rowX, ry, rowW, rowH, bg);
        const auto& label = *rows[static_cast<std::size_t>(i)];
        uiLabel(renderer, rowX + 18, ry + (rowH - label.h) / 2, label, fg, bg);
        const auto* value = values[static_cast<std::size_t>(i)];
        if (value) {
            uiLabel(renderer, rowX + rowW - 18 - value->w, ry + (rowH - value->h) / 2, *value,
                    selected ? kWhite : kMutedInk, bg);
        }
        if (i == 0 || i == 4) {
            // Section separators; never draw across the active selection.
            if (!selected)
                uiRect(renderer, rowX + 14, ry + rowH - 1, rowW - 28, 1, kRule);
        }
    }
    uiRect(renderer, x + 20, y + 321, w - 40, 1, kRule);
    centerLabel(renderer, x, y + 326, w, 38, kFooter, kMutedInk, kPanel);
}

} // namespace pm2
