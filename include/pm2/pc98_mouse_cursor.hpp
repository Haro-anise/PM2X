#pragma once

#include "pm2/framebuffer.hpp"
#include "pm2/pc98_resource_catalog.hpp"
#include "pm2/presentation_input.hpp"

namespace pm2 {
class Pc98MouseCursor {
public:
    Pc98MouseCursor();
    [[nodiscard]] const Pc98ItemIconImage& image() const noexcept { return image_; }
    [[nodiscard]] bool hasTextWaitCursor() const noexcept;
    [[nodiscard]] const Pc98ItemIconImage& textWaitImage(bool onPhase) const noexcept {
        return onPhase ? textWaitOn_ : textWaitOff_;
    }
    bool draw(Image& target, const Pc98PaletteTable& palette, int hostX, int hostY,
              const PresentationInputViewport& viewport,
              bool keepSpriteInsideSource = true) const;
    bool drawTextWait(Image& target, const Pc98PaletteTable& palette,
                      int sourceXByte, int sourceY, bool onPhase,
                      const PresentationInputViewport& viewport) const;
private:
    Pc98ItemIconImage image_;
    Pc98ItemIconImage textWaitOff_;
    Pc98ItemIconImage textWaitOn_;
};
} // namespace pm2
