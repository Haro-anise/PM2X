#include "pm2/pc98_resource_catalog.hpp"

#include "pm2/pc98_palette.hpp"
#include "pm2/pc98_icon88_data.hpp"
#include "pm2/resource_provider.hpp"

#include <algorithm>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pm2 {
bool Pc98ResourceCatalog::decodePalette(std::string resource, int record,
                                        int target, const Pt1Part& part,
                                        Pc98PaletteTable& table,
                                        std::string& error) {
    error.clear();
    if (target < 0 || target >= 8) {
        error = "PC-98 palette target is outside 0..7";
        return false;
    }
    if (part.attribute != Pt1Attribute::Binary || part.data.size() != 96U) {
        error = "unsupported PC-98 PT1 palette record in " + resource;
        return false;
    }

    Pc98PaletteTable decoded;
    decoded.record = record;
    decoded.resource = std::move(resource);
    try {
        const auto hsb = decodePc98HsbPalette(part.data);
        decoded.sourceHsb = hsb;
        decoded.hasSourceHsb = true;
        const auto rgb4 = pc98NormalAnalogPalette(hsb);
        decoded.hardwareColors = rgb4;
        decoded.committedModes.fill(Pc98HardwareMode::Analog);
        for (std::size_t index = 0; index < decoded.colors.size(); ++index) {
            const auto host = pc98Rgb4ToHostRgb8(rgb4[index]);
            decoded.colors[index] = Pc98Rgb{host.red, host.green, host.blue};
        }
    } catch (const std::exception& exception) {
        error = "invalid PC-98 normal-analog H/S/B palette in " +
                decoded.resource + ": " + exception.what();
        return false;
    }
    decoded.active = true;
    table = std::move(decoded);
    return true;
}

Pc98ItemIconReference resolvePc98ItemIcon(int icon) {
    Pc98ItemIconReference result;
    result.icon = icon;
    if (icon == 0) return result;
    if (icon < 0) {
        result.kind = Pc98ItemIconReferenceKind::Invalid;
        return result;
    }

    result.kind = Pc98ItemIconReferenceKind::Part;
    if (icon >= 88 && icon < 98) {
        result.resource = "ICON88.PT1";
        result.partIndex = static_cast<std::size_t>(icon - 88);
        return result;
    }
    result.resource = "ICON.PT1";
    if (icon >= 98) icon -= 10;
    result.partIndex = static_cast<std::size_t>(icon - 1);
    return result;
}

namespace {

bool isItemIconResource(const std::string& resource) {
    return resource == "ICON.PT1" || resource == "ICON88.PT1";
}

bool isImagePart(Pt1Attribute attribute) {
    return attribute == Pt1Attribute::Compressed ||
           attribute == Pt1Attribute::Uncompressed;
}

bool validMaskedPair(const std::vector<Pt1Part>& parts, std::size_t index) {
    if (index + 1U >= parts.size()) return false;
    const auto& mask = parts[index];
    const auto& image = parts[index + 1U];
    return mask.attribute == Pt1Attribute::Mask &&
           isImagePart(image.attribute) && mask.x == image.x &&
           mask.y == image.y && mask.widthBytes == image.widthBytes &&
           mask.height == image.height;
}

std::optional<Pc98ItemIconImage> extractItemIconPart(
    const Pt1File& file, std::size_t partIndex) {
    if (partIndex >= file.parts.size()) {
        return std::nullopt;
    }
    const auto& part = file.parts[partIndex];
    const Pt1Part* imagePart = &part;
    const Pt1Part* maskPart = nullptr;
    if (part.attribute == Pt1Attribute::Mask) {
        if (!validMaskedPair(file.parts, partIndex)) return std::nullopt;
        maskPart = &part;
        imagePart = &file.parts[partIndex + 1U];
    } else if (isImagePart(part.attribute)) {
        if (partIndex > 0U && validMaskedPair(file.parts, partIndex - 1U)) {
            maskPart = &file.parts[partIndex - 1U];
        }
    } else {
        return std::nullopt;
    }

    const auto width = static_cast<int>(imagePart->widthBytes) * 8;
    const auto height = static_cast<int>(imagePart->height);
    if (width <= 0 || height <= 0 ||
        !pt1ImagePixelAt(*imagePart, 0U, 0U)) {
        return std::nullopt;
    }

    Pc98ItemIconImage image;
    image.width = width;
    image.height = height;
    const auto pixelCount = static_cast<std::size_t>(width) *
                            static_cast<std::size_t>(height);
    image.indexedPixels.resize(pixelCount);
    image.alpha.resize(pixelCount);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto target = static_cast<std::size_t>(y) *
                                    static_cast<std::size_t>(width) +
                                static_cast<std::size_t>(x);
            const auto pixel = pt1ImagePixelAt(
                *imagePart, static_cast<std::size_t>(x),
                static_cast<std::size_t>(y));
            if (!pixel) return std::nullopt;
            image.indexedPixels[target] = *pixel;
            if (maskPart == nullptr) {
                image.alpha[target] = 255U;
            } else {
                const auto keeps = pt1MaskKeepsDestinationAt(
                    *maskPart, static_cast<std::size_t>(x),
                    static_cast<std::size_t>(y));
                if (!keeps) return std::nullopt;
                image.alpha[target] = *keeps ? 0U : 255U;
            }
        }
    }
    return image;
}

} // namespace

void Pc98VisualCatalog::loadItemIcons(const ResourceProvider& resources) {
    for (const auto* name : {"ICON.PT1", "ICON88.PT1"}) {
        std::string error;
        try {
            const auto bytes = resources.read(name);
            (void)loadItemIconResource(name, bytes, error);
        } catch (const std::exception& exception) {
            auto& bank = itemIconBanks_[name];
            bank.parts.clear();
            bank.error = exception.what();
        }
    }

    const auto guardianBank = itemIconBanks_.find("ICON88.PT1");
    if (guardianBank != itemIconBanks_.end() &&
        guardianBank->second.error.empty() &&
        std::any_of(guardianBank->second.parts.begin(),
                    guardianBank->second.parts.end(),
                    [](const auto& part) { return part.has_value(); }))
        return;

    // The retail game keeps guardian ICON88 in resident bank 100, not its
    // LBX. The identical source data is already compiled into the executable;
    // the normal runtime must not depend on an external assembly checkout.
    // A standalone retail file (when present) retains priority above.
    std::string embeddedError;
    (void)loadItemIconResource("ICON88.PT1", pc98Icon88Pt1Bytes(),
                               embeddedError);
}

bool Pc98VisualCatalog::loadItemIconResource(
    std::string resource, std::span<const std::uint8_t> bytes,
    std::string& error) {
    error.clear();
    if (!isItemIconResource(resource)) {
        error = "unsupported PC-98 item icon resource " + resource;
        return false;
    }

    ItemIconBank bank;
    try {
        const auto decoded = ClassicPt1Decoder::decode(bytes, resource);
        bank.parts.resize(decoded.parts.size());
        for (std::size_t index = 0; index < decoded.parts.size(); ++index) {
            bank.parts[index] = extractItemIconPart(decoded, index);
        }
    } catch (const std::exception& exception) {
        bank.error = exception.what();
        error = bank.error;
        itemIconBanks_[std::move(resource)] = std::move(bank);
        return false;
    }
    itemIconBanks_[std::move(resource)] = std::move(bank);
    return true;
}

Pc98ItemIconLookup Pc98VisualCatalog::itemIcon(int icon) const {
    Pc98ItemIconLookup result;
    result.reference = resolvePc98ItemIcon(icon);
    switch (result.reference.kind) {
    case Pc98ItemIconReferenceKind::None:
        result.status = Pc98ItemIconLookupStatus::NoIcon;
        return result;
    case Pc98ItemIconReferenceKind::Invalid:
        result.status = Pc98ItemIconLookupStatus::InvalidId;
        result.diagnostic = "invalid negative PC-98 ITEMPRN icon ID";
        return result;
    case Pc98ItemIconReferenceKind::Part:
        break;
    }

    const auto bank = itemIconBanks_.find(result.reference.resource);
    if (bank == itemIconBanks_.end()) {
        result.status = Pc98ItemIconLookupStatus::ResourceUnavailable;
        result.diagnostic = "PC-98 item icon resource " +
                            result.reference.resource + " was not loaded";
        return result;
    }
    if (!bank->second.error.empty()) {
        result.status = Pc98ItemIconLookupStatus::ResourceUnavailable;
        result.diagnostic = "PC-98 item icon resource " +
                            result.reference.resource + " unavailable: " +
                            bank->second.error;
        return result;
    }
    if (result.reference.partIndex >= bank->second.parts.size() ||
        !bank->second.parts[result.reference.partIndex]) {
        result.status = Pc98ItemIconLookupStatus::PartUnavailable;
        result.diagnostic = "PC-98 item icon " + std::to_string(icon) +
                            " selects missing/non-drawable " +
                            result.reference.resource + " part " +
                            std::to_string(result.reference.partIndex);
        return result;
    }

    result.status = Pc98ItemIconLookupStatus::Available;
    result.image = &*bank->second.parts[result.reference.partIndex];
    return result;
}

void Pc98VisualCatalog::loadHudPatterns(const ResourceProvider& resources) {
    hudRetailLoadAttempted_ = true;
    hudLoadFailures_.clear();
    // KOSO4/PICTUER.ASM PT_CLEND_LD includes FXCLND (calendar frame),
    // then FXNUM/FXBIGN/FXMONTH/FXWEEK (live calendar values).  The
    // original PT_CLEND_FRM explicitly draws FXCLND; it is NOT guaranteed
    // to have been baked into the room background on this renderer path.
    // FXPROF remains part of the existing indexed room page.
    constexpr std::array<std::string_view, 11> names{
        "FXCLND", "FXNUM", "FXBIGN", "FXMONTH", "FXWEEK", "FXMIDN",
        "FXCOVER", "FXBLOOD", "FXUNIT", "FXSCHD", "FXKAZA"};
    for (const auto stem : names) {
        std::string name(stem);
        name += ".PT1";
        hudBanks_.erase(name); // Never reuse stale parts after reloading.
        if (!resources.has(name)) {
            hudLoadFailures_[name] = "resource missing from retail data";
            continue;
        }
        try {
            std::string error;
            if (!loadHudPatternResource(name, resources.read(name), error)) {
                hudLoadFailures_[name] = error;
                hudBanks_.erase(name);
            }
        } catch (const std::exception& exception) {
            hudLoadFailures_[name] = exception.what();
            hudBanks_.erase(name);
        }
    }
}

bool Pc98VisualCatalog::loadHudPatternResource(
    std::string resource, std::span<const std::uint8_t> bytes,
    std::string& error) {
    error.clear();
    constexpr std::array<std::string_view, 11> allowed{
        "FXCLND.PT1", "FXNUM.PT1", "FXBIGN.PT1", "FXMONTH.PT1", "FXWEEK.PT1",
        "FXMIDN.PT1", "FXCOVER.PT1", "FXBLOOD.PT1",
        "FXUNIT.PT1", "FXSCHD.PT1", "FXKAZA.PT1"};
    if (std::find(allowed.begin(), allowed.end(), resource) == allowed.end()) {
        error = "unsupported PC-98 HUD pattern " + resource;
        return false;
    }
    try {
        const auto decoded = ClassicPt1Decoder::decode(bytes, resource);
        ItemIconBank bank;
        bank.parts.resize(decoded.parts.size());
        for (std::size_t i = 0; i < decoded.parts.size(); ++i)
            bank.parts[i] = extractItemIconPart(decoded, i);
        hudBanks_[std::move(resource)] = std::move(bank);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

const Pc98ItemIconImage* Pc98VisualCatalog::hudPart(
    std::string_view resource, std::size_t part) const noexcept {
    const auto found = hudBanks_.find(resource);
    if (found == hudBanks_.end() ||
        part >= found->second.parts.size()) return nullptr;
    const auto& image = found->second.parts[part];
    return image ? &*image : nullptr;
}

std::string Pc98VisualCatalog::hudPartDiagnostic(
    std::string_view resource, std::size_t part) const {
    if (!hudRetailLoadAttempted_ || hudPart(resource, part) != nullptr)
        return {};
    const auto failed = hudLoadFailures_.find(resource);
    if (failed != hudLoadFailures_.end()) {
        return "PC-98 HUD " + std::string(resource) + " unavailable: " +
               failed->second;
    }
    return "PC-98 HUD " + std::string(resource) + " part " +
           std::to_string(part) + " unavailable";
}

void Pc98VisualCatalog::loadNewGameFrames(const ResourceProvider& resources) {
    newGameRetailLoadAttempted_ = true;
    newGameLoadFailures_.clear();
    for (const auto* name : {"FRMNAMEL.PT1", "FRMNAMER.PT1",
                             "FRMBORTL.PT1", "FRMBORTR.PT1",
                             "FRMBWEEK.PT1"}) {
        newGameFrames_.erase(name);
        if (!resources.has(name)) {
            newGameLoadFailures_[name] = "resource missing from retail data";
            continue;
        }
        try {
            std::string error;
            if (!loadNewGameFrameResource(name, resources.read(name), error)) {
                newGameLoadFailures_[name] = error;
                newGameFrames_.erase(name);
            }
        } catch (const std::exception& exception) {
            newGameLoadFailures_[name] = exception.what();
            newGameFrames_.erase(name);
        }
    }
}

bool Pc98VisualCatalog::loadNewGameFrameResource(
    std::string resource, std::span<const std::uint8_t> bytes,
    std::string& error) {
    error.clear();
    constexpr std::array<std::string_view, 5> allowed{
        "FRMNAMEL.PT1", "FRMNAMER.PT1", "FRMBORTL.PT1",
        "FRMBORTR.PT1", "FRMBWEEK.PT1"};
    if (std::find(allowed.begin(), allowed.end(), resource) == allowed.end()) {
        error = "unsupported PC-98 NAMEIN pattern " + resource;
        return false;
    }
    try {
        const auto decoded = ClassicPt1Decoder::decode(bytes, resource);
        auto extracted = extractItemIconPart(decoded, 0);
        if (!extracted) {
            error = "PC-98 NAMEIN pattern 0 unavailable: " + resource;
            return false;
        }
        newGameFrames_[std::move(resource)] = std::move(*extracted);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

const Pc98ItemIconImage* Pc98VisualCatalog::newGameFrame(
    std::string_view resource) const {
    const auto found = newGameFrames_.find(resource);
    return found == newGameFrames_.end() ? nullptr : &found->second;
}

std::string Pc98VisualCatalog::newGameFrameDiagnostic(
    std::string_view resource) const {
    if (!newGameRetailLoadAttempted_ || newGameFrame(resource) != nullptr)
        return {};
    const auto issue = newGameLoadFailures_.find(resource);
    return "PC-98 NAMEIN frame " + std::string(resource) +
           " unavailable: " + (issue == newGameLoadFailures_.end()
                ? "required frame part missing" : issue->second);
}

void Pc98VisualCatalog::loadMainCommandPattern(const ResourceProvider& resources) {
    mainCommandRetailLoadAttempted_ = true;
    commandLoadFailures_.clear();
    mainCommandPattern_.reset();
    commandCursorPatterns_ = {};
    disabledCommandPatterns_ = {};
    const auto loadMain = [&]() {
        const std::string name = "FXCMND.PT1";
        if (!resources.has(name)) {
            commandLoadFailures_[name] = "resource missing from retail data";
            return;
        }
        try {
            std::string error;
            if (!loadMainCommandPatternResource(resources.read(name), error))
                commandLoadFailures_[name] = error;
        } catch (const std::exception& exception) {
            commandLoadFailures_[name] = exception.what();
            mainCommandPattern_.reset();
        }
    };
    loadMain();
    for (const auto* name : {"FXCMN2.PT1", "FXCMN3.PT1"}) {
        if (!resources.has(name)) {
            commandLoadFailures_[name] = "resource missing from retail data";
            continue;
        }
        try {
            std::string error;
            if (!loadCommandOverlayResource(name, resources.read(name), error))
                commandLoadFailures_[name] = error;
        } catch (const std::exception& exception) {
            commandLoadFailures_[name] = exception.what();
            if (std::string_view(name) == "FXCMN2.PT1")
                commandCursorPatterns_ = {};
            else
                disabledCommandPatterns_ = {};
        }
    }
}

bool Pc98VisualCatalog::loadMainCommandPatternResource(
    std::span<const std::uint8_t> bytes, std::string& error) {
    mainCommandPattern_.reset();
    error.clear();
    try {
        const auto decoded = ClassicPt1Decoder::decode(bytes, "FXCMND.PT1");
        auto image = extractItemIconPart(decoded, 0);
        if (!image || image->width != 160 || image->height != 96) {
            error = "PC-98 WIDCMND FXCMND pattern zero is not 160x96";
            return false;
        }
        mainCommandPattern_ = std::move(*image);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

const Pc98ItemIconImage* Pc98VisualCatalog::mainCommandPattern() const noexcept {
    return mainCommandPattern_ ? &*mainCommandPattern_ : nullptr;
}


bool Pc98VisualCatalog::loadCommandOverlayResource(
    std::string_view resource, std::span<const std::uint8_t> bytes,
    std::string& error) {
    error.clear();
    const bool cursors = resource == "FXCMN2.PT1";
    if (!cursors && resource != "FXCMN3.PT1") {
        error = "unsupported PC-98 WIDCMND overlay resource";
        return false;
    }
    auto& destination = cursors ? commandCursorPatterns_ : disabledCommandPatterns_;
    destination = {};
    try {
        const auto decoded = ClassicPt1Decoder::decode(bytes, std::string(resource));
        if (decoded.parts.size() != (cursors ? 4U : 2U)) {
            error = "unexpected PC-98 WIDCMND overlay part count";
            return false;
        }
        const std::size_t second = cursors ? 2U : 1U;
        const auto firstImage = extractItemIconPart(decoded, 0);
        const auto secondImage = extractItemIconPart(decoded, second);
        if (!firstImage || !secondImage || firstImage->width != 40 ||
            firstImage->height != (cursors ? 32 : 31) ||
            secondImage->width != (cursors ? 160 : 40) ||
            secondImage->height != (cursors ? 27 : 31) ||
            (cursors && (decoded.parts[0].attribute != Pt1Attribute::Mask ||
                         decoded.parts[2].attribute != Pt1Attribute::Mask))) {
            error = "PC-98 WIDCMND overlay dimensions/mask do not match ASM";
            return false;
        }
        destination[0] = std::move(*firstImage);
        destination[1] = std::move(*secondImage);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

const Pc98ItemIconImage* Pc98VisualCatalog::commandCursorPattern(
    bool schedule) const noexcept {
    const auto& part = commandCursorPatterns_[schedule ? 1U : 0U];
    return part ? &*part : nullptr;
}

const Pc98ItemIconImage* Pc98VisualCatalog::disabledCommandPattern(
    bool girl) const noexcept {
    const auto& part = disabledCommandPatterns_[girl ? 0U : 1U];
    return part ? &*part : nullptr;
}

std::string Pc98VisualCatalog::mainCommandAssetDiagnostic(
    std::string_view resource) const {
    if (!mainCommandRetailLoadAttempted_) return {};
    bool available = false;
    if (resource == "FXCMND.PT1")
        available = mainCommandPattern_.has_value();
    else if (resource == "FXCMN2.PT1")
        available = commandCursorPatterns_[0].has_value() &&
                    commandCursorPatterns_[1].has_value();
    else if (resource == "FXCMN3.PT1")
        available = disabledCommandPatterns_[0].has_value() &&
                    disabledCommandPatterns_[1].has_value();
    else
        return {};
    if (available) return {};
    const auto found = commandLoadFailures_.find(resource);
    return "PC-98 main command " + std::string(resource) +
           " unavailable: " +
           (found != commandLoadFailures_.end()
                ? found->second : "required source part missing");
}

void Pc98VisualCatalog::loadSpecialTextFramePatterns(
    const ResourceProvider& resources) {
    specialTextRetailLoadAttempted_ = true;
    specialTextFrame_.reset();
    specialTextLoadFailure_.clear();
    if (!resources.has("SSTEXT2.PT1")) {
        specialTextLoadFailure_ = "resource missing from retail data";
        return;
    }
    try {
        std::string error;
        if (!loadSpecialTextFramePatternResource(
                resources.read("SSTEXT2.PT1"), error))
            specialTextLoadFailure_ = error;
    } catch (const std::exception& exception) {
        specialTextLoadFailure_ = exception.what();
        specialTextFrame_.reset();
    }
}

bool Pc98VisualCatalog::loadSpecialTextFramePatternResource(
    std::span<const std::uint8_t> bytes, std::string& error) {
    specialTextFrame_.reset();
    error.clear();
    try {
        const auto decoded = ClassicPt1Decoder::decode(bytes, "SSTEXT2.PT1");
        if (decoded.parts.size() < 2U ||
            decoded.parts[0].attribute != Pt1Attribute::Mask ||
            !validMaskedPair(decoded.parts, 0U) ||
            decoded.parts[0].x != 0U || decoded.parts[0].y != 0U ||
            decoded.parts[0].widthBytes != 34U ||
            decoded.parts[0].height != 127U) {
            error = "PC-98 SSTEXT2 has an invalid MASK_PTX frame pair";
            return false;
        }
        auto frame = extractItemIconPart(decoded, 1U);
        if (!frame || frame->width != 272 || frame->height != 127) {
            error = "PC-98 SSTEXT2 special frame dimensions invalid";
            return false;
        }
        specialTextFrame_ = std::move(*frame);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

const Pc98ItemIconImage* Pc98VisualCatalog::specialTextFrame() const noexcept {
    return specialTextFrame_ ? &*specialTextFrame_ : nullptr;
}

std::string Pc98VisualCatalog::specialTextFrameDiagnostic() const {
    if (!specialTextRetailLoadAttempted_ || specialTextFrame_)
        return {};
    return "PC-98 special text frame SSTEXT2.PT1 unavailable: " +
           (specialTextLoadFailure_.empty()
                ? "required source mask/image pair missing"
                : specialTextLoadFailure_);
}

void Pc98VisualCatalog::loadFrameCornerPatterns(const ResourceProvider& resources) {
    frameCornerRetailLoadAttempted_ = true;
    frameCornerLoadFailure_.clear();
    selectorFrameCorners_ = {};
    multiSelectFrameCorners_ = {};
    thinFrameCorners_ = {};
    if (!resources.has("FXKAZA.PT1")) {
        frameCornerLoadFailure_ = "resource missing from retail data";
        return;
    }
    try {
        std::string error;
        if (!loadFrameCornerPatternResource(resources.read("FXKAZA.PT1"),
                                            error))
            frameCornerLoadFailure_ = error;
    } catch (const std::exception& exception) {
        frameCornerLoadFailure_ = exception.what();
        selectorFrameCorners_ = {};
        multiSelectFrameCorners_ = {};
        thinFrameCorners_ = {};
    }
}

bool Pc98VisualCatalog::loadFrameCornerPatternResource(
    std::span<const std::uint8_t> bytes, std::string& error) {
    multiSelectFrameCorners_ = {};
    thinFrameCorners_ = {};
    selectorFrameCorners_ = {};
    error.clear();
    try {
        const auto decoded = ClassicPt1Decoder::decode(bytes, "FXKAZA.PT1");
        if (decoded.parts.size() < 12U) {
            error = "PC-98 FXKAZA has fewer than 12 parts";
            return false;
        }
        std::array<std::optional<Pc98ItemIconImage>, 4> decodedMultiCorners{};
        std::array<std::optional<Pc98ItemIconImage>, 4> decodedThinCorners{};
        std::array<std::optional<Pc98ItemIconImage>, 4> decodedSelectorCorners{};
        for (std::size_t i = 0; i < decodedMultiCorners.size(); ++i) {
            auto selectorPart = extractItemIconPart(decoded, i);
            if (!selectorPart || selectorPart->width != 16 ||
                selectorPart->height != 16) {
                error = "PC-98 FXKAZA selector corner dimensions invalid";
                return false;
            }
            decodedSelectorCorners[i] = std::move(*selectorPart);
            auto multiPart = extractItemIconPart(decoded, 4U + i);
            if (!multiPart || multiPart->width != 16 ||
                multiPart->height != 16) {
                error = "PC-98 FXKAZA multiselect corner dimensions invalid";
                return false;
            }
            decodedMultiCorners[i] = std::move(*multiPart);
            auto thinPart = extractItemIconPart(decoded, 8U + i);
            if (!thinPart || thinPart->width != 16 ||
                thinPart->height != (i < 2U ? 4 : 5)) {
                error = "PC-98 FXKAZA thin corner dimensions invalid";
                return false;
            }
            decodedThinCorners[i] = std::move(*thinPart);
        }
        selectorFrameCorners_ = std::move(decodedSelectorCorners);
        multiSelectFrameCorners_ = std::move(decodedMultiCorners);
        thinFrameCorners_ = std::move(decodedThinCorners);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

const Pc98ItemIconImage* Pc98VisualCatalog::selectorFrameCorner(
    std::size_t corner) const noexcept {
    if (corner >= selectorFrameCorners_.size()) return nullptr;
    const auto& part = selectorFrameCorners_[corner];
    return part ? &*part : nullptr;
}

const Pc98ItemIconImage* Pc98VisualCatalog::multiSelectFrameCorner(
    std::size_t corner) const noexcept {
    if (corner >= multiSelectFrameCorners_.size()) return nullptr;
    const auto& part = multiSelectFrameCorners_[corner];
    return part ? &*part : nullptr;
}

const Pc98ItemIconImage* Pc98VisualCatalog::thinFrameCorner(
    std::size_t corner) const noexcept {
    if (corner >= thinFrameCorners_.size()) return nullptr;
    const auto& part = thinFrameCorners_[corner];
    return part ? &*part : nullptr;
}

std::string Pc98VisualCatalog::frameCornerDiagnostic() const {
    if (!frameCornerRetailLoadAttempted_) return {};
    if (std::all_of(thinFrameCorners_.begin(), thinFrameCorners_.end(),
                    [](const auto& part) { return part.has_value(); }) &&
        std::all_of(selectorFrameCorners_.begin(), selectorFrameCorners_.end(),
                    [](const auto& part) { return part.has_value(); }) &&
        std::all_of(multiSelectFrameCorners_.begin(),
                    multiSelectFrameCorners_.end(),
                    [](const auto& part) { return part.has_value(); }))
        return {};
    return "PC-98 frame corner FXKAZA.PT1 unavailable: " +
           (frameCornerLoadFailure_.empty()
                ? "required source corner part missing"
                : frameCornerLoadFailure_);
}

} // namespace pm2
