#include "pc98_script_session_shared.hpp"

// Video, pattern, animation, text and frame operations owned by Pc98ScriptSession.

namespace pm2 {
namespace {
constexpr std::array<std::size_t, 25> kPt1BankCapacities{
    65532, 21998, 34528, 9002, 32738, 32792, 32700, 19990, 19920,
    43532, 51532, 32766, 32764, 5532, 12800, 13800, 13000, 10000,
    16000, 21800, 21800, 21800, 8500, 52200, 30976,
};
}

std::string Pc98ScriptSession::resolvePatternFilename(
    const std::string& value) const {
    auto result = value;
    while (!result.empty() &&
           (result.back() == '\0' || result.back() == ' ' ||
            result.back() == '\t' || result.back() == '\r' ||
            result.back() == '\n')) {
        result.pop_back();
    }
    std::size_t first = 0;
    while (first < result.size() &&
           (result[first] == ' ' || result[first] == '\t' ||
            result[first] == '\r' || result[first] == '\n')) {
        ++first;
    }
    if (first != 0) {
        result.erase(0, first);
    }
    if (result.empty()) {
        return {};
    }
    const auto dot = result.find_last_of('.');
    if (dot == std::string::npos) {
        result += ".PT1";
    }
    return normalized(std::move(result));
}

Pc98ScriptSession::PatternBank& Pc98ScriptSession::selectedPatternBank() {
    return patternBanks_[selectedPatternBank_];
}

const Pc98ScriptSession::PatternBank* Pc98ScriptSession::findPatternBank(
    std::int32_t bank) const {
    const auto found = patternBanks_.find(bank);
    return found == patternBanks_.end() ? nullptr : &found->second;
}

void Pc98ScriptSession::setPatternError(PmBasicAbiState& state,
                                        std::int32_t code,
                                        std::string detail) {
    // BBERROR_FAR sets FLAGERROR and returns an error code in the internal
    // C1PAT* AX.  PP_PTBK/PTLD/PTLA/PTX do not copy that internal AX back to
    // REG_AX, so preserve the caller's register and expose the error through
    // the same process-wide flag plus an explicit diagnostic projection.
    writeVariable(state, "FLAGERROR", code);
    writeVariable(state, "PM2_PT_LAST_ERROR", code);
    writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", std::move(detail));
}

void Pc98ScriptSession::setPatternOperationError(PmBasicAbiState& state,
                                                  std::string detail) {
    // C1PATPTX returns AX=1 for a missing/end record but does not call
    // BBERROR_FAR. PP_PTX discards that internal return, so keep FLAGERROR
    // untouched and expose the failed operation only in the host projection.
    writeVariable(state, "PM2_PT_LAST_ERROR", 1);
    writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", std::move(detail));
}

void Pc98ScriptSession::setFaceError(PmBasicAbiState& state,
                                     std::int32_t code,
                                     std::string detail) {
    // C1PATLDA/ C1PATPTX report face-load failures through FLAGERROR; the
    // TXFACE wrapper itself has no script-visible return value. Preserve the
    // currently displayed face (the original VRAM is not implicitly erased)
    // while exposing the failed operation to the host projection.
    writeVariable(state, "FLAGERROR", code);
    writeVariable(state, "PM2_TXFACE_LAST_ERROR", code);
    writeStringVariable(state, "PM2_TXFACE_LAST_ERROR_TEXT", std::move(detail));
}

void Pc98ScriptSession::clearFace(PmBasicAbiState& state) {
    face_ = RetailFaceState{};
    face_.bank = 5;
    face_.record = -1;
    face_.layer = 1;
    writeVariable(state, "PM2_TXFACE_ACTIVE", 0);
    writeVariable(state, "PM2_TXFACE_RASTERIZED", 0);
    writeVariable(state, "PM2_TXFACE_WINDOW", 0);
    writeVariable(state, "PM2_TXFACE_BANK", face_.bank);
    writeVariable(state, "PM2_TXFACE_RECORD", face_.record);
    writeVariable(state, "PM2_TXFACE_X", 0);
    writeVariable(state, "PM2_TXFACE_Y", 0);
    writeVariable(state, "PM2_TXFACE_SOURCE_X", 0);
    writeVariable(state, "PM2_TXFACE_SOURCE_Y", 0);
    writeVariable(state, "PM2_TXFACE_WIDTH", 0);
    writeVariable(state, "PM2_TXFACE_HEIGHT", 0);
    writeVariable(state, "PM2_TXFACE_MODE", 0);
    writeVariable(state, "PM2_TXFACE_LAYER", face_.layer);
    writeVariable(state, "PM2_TXFACE_MASK", 0);
    writeVariable(state, "PM2_TXFACE_PALETTE", 0);
    writeVariable(state, "PM2_TXFACE_PIXEL_COUNT", 0);
    writeVariable(state, "PM2_TXFACE_VISIBLE_PIXELS", 0);
    writeVariable(state, "PM2_TXFACE_LAST_ERROR", 0);
    writeStringVariable(state, "PM2_TXFACE_LAST_ERROR_TEXT", {});
    writeStringVariable(state, "PM2_TXFACE_LAST_RESOURCE", {});
    writeStringVariable(state, "PM2_TXFACE_SOURCE_SCRIPT", state.sourceScript);
    writeVariable(state, "PM2_TXFACE_SOURCE_LINE",
                  static_cast<std::int32_t>(state.sourceLine));
}

void Pc98ScriptSession::updateTextFacePosition(PmBasicAbiState& state,
                                                std::int32_t type,
                                                std::int32_t x,
                                                std::int32_t y,
                                                std::int32_t facePosition) {
    const auto& geometry = textFaceDefault(type);
    auto faceX = x;
    auto faceY = y;

    // This is WID_TEXT_LOCATE from WIDTEXT.ASM, including the special
    // profile-window corrections for text types 16..18.  x/width are PC-98
    // byte coordinates; y/height are scanlines.
    if (facePosition == 3) {
        faceX = x + 1;
        faceY = y - geometry.height - 2;
    } else if (facePosition == 4) {
        faceX = x + kTextWindowDefaults[static_cast<std::size_t>(type)].width +
                2 - geometry.widthBytes - 1;
        faceY = y - geometry.height - 2;
    } else if (facePosition == 1) {
        if (type >= 16 && type <= 18) {
            faceX += 2;
        }
        faceX -= geometry.widthBytes;
    } else {
        faceX += kTextWindowDefaults[static_cast<std::size_t>(type)].width + 2;
        if (type == 9) {
            --faceX;
        }
        if (type >= 16 && type <= 18) {
            --faceX;
        }
    }

    const auto profileWindow = type >= 16 && type <= 18;
    if (profileWindow) {
        faceY -= 6;
        faceY += 18;
    } else {
        faceY += 8;
    }

    writeVariable(state, textKey("X", type), x);
    writeVariable(state, textKey("Y", type), y);
    writeVariable(state, textKey("FACE", type), facePosition);
    writeVariable(state, textKey("FACE_X", type), faceX);
    writeVariable(state, textKey("FACE_Y", type), faceY);
    writeVariable(state, textKey("FACE_WIDTH", type), geometry.widthBytes);
    writeVariable(state, textKey("FACE_HEIGHT", type), geometry.height);
    // WID_TEXT_LOCATE writes AX directly to WINDOW_F_BAK (style+10).
    // AX=0 disables the face frame and its backup even for style 11.
    writeVariable(state, textKey("FACE_BACKUP", type), facePosition);
    writeVariable(state, textKey("FACE_BACKUP_X", type), faceX - (profileWindow ? 2 : 1));
    writeVariable(state, textKey("FACE_BACKUP_Y", type), faceY - (profileWindow ? 18 : 8));
    // WID_TEXT_LOCATE sets the active text cursor after applying its
    // type-specific profile-window adjustment.
    const auto textX = x + ((type >= 16 && type <= 18)
                                ? kPc98ProfileTextXOffsetBytes
                                : kPc98LocatedTextXOffsetBytes);
    const auto textY = y + ((type >= 16 && type <= 18)
                                ? kPc98ProfileTextYOffsetScanlines
                                : kPc98LocatedTextYOffsetScanlines);
    writeVariable(state, textKey("TEXT_X", type), textX);
    writeVariable(state, textKey("TEXT_Y", type), textY);
    writeVariable(state, textKey("SCROLL_BASE_X", type), textX);
    writeVariable(state, textKey("SCROLL_BASE_Y", type), textY);
}

bool Pc98ScriptSession::loadGeneratedFace(PmBasicAbiState& state,
                                         std::string resource) {
    const auto savedOrigin = state.callOrigin;
    auto savedArguments = std::move(state.stringArguments);
    auto savedExpressions = std::move(state.argumentExpressions);
    state.callOrigin = PmBasicAbiCallOrigin::HostGenerated;
    state.stringArguments = {std::move(resource)};
    state.argumentExpressions = state.stringArguments;
    const auto restore = [&]() {
        state.callOrigin = savedOrigin;
        state.stringArguments = std::move(savedArguments);
        state.argumentExpressions = std::move(savedExpressions);
    };
    try {
        const auto loaded = loadFace(state);
        restore();
        return loaded;
    } catch (...) {
        restore();
        throw;
    }
}

bool Pc98ScriptSession::loadFace(PmBasicAbiState& state) {
    const auto type = readVariable(state, "PM2_TX_CURRENT");
    if (!validTextWindow(type)) {
        throw Error("TXFACE has no valid current text window");
    }
    std::string name;
    if (state.callOrigin == PmBasicAbiCallOrigin::Source) {
        // TXFACE -> WID_TEXT_FACE uses the DS:REG_SI pointer only.
        // An empty guest filename must not resurrect the previous host SI.
        if (!state.readGuestString) throw Error("TXFACE requires guest DATA");
        name = state.readGuestString(static_cast<std::uint16_t>(state.si));
    } else if (!state.stringArguments.empty()) {
        name = state.stringArguments.front();
    } else {
        name = readStringVariable(state, "SI");
    }
    const auto resource = resolvePatternFilename(name);
    if (resource.empty()) {
        setFaceError(state, 120, "TXFACE filename is empty");
        return false;
    }

    try {
        // PT_FACE selects ARAVRM and BNK_FACE, then FILE_INIT/C1PATLDA
        // replace that shared pattern bank before PATTAN_PTX draws record 0.
        // Preserve those observable bank effects for TXFACE and TXSYU as well
        // as the decoded face projection used by the page renderer.
        patternDrawTarget_ = false;
        writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
        selectedPatternBank_ = 5;
        video_.legacyWritePage().selectedBank = selectedPatternBank_;
        writeVariable(state, "PM2_PTBK_BANK", selectedPatternBank_);
        writeVariable(state, "PM2_PTMD_MODE", ptmdOverlapMode_);
        writeVariable(state, "PM2_PT_ACTIVE",
                      video_.legacyWritePage().active ? 1 : 0);
        writeStringVariable(state, "PM2_PT_SOURCE_SCRIPT", state.sourceScript);
        writeVariable(state, "PM2_PT_SOURCE_LINE",
                      static_cast<std::int32_t>(state.sourceLine));
        clearPattern(state);
        if (!loadGeneratedPattern(state, resource, true)) {
            const auto detail = readStringVariable(state, "PM2_PT_LAST_ERROR_TEXT");
            setFaceError(state, 120,
                         "TXFACE PT1 load failed: " + detail);
            return false;
        }

        const auto* bank = findPatternBank(selectedPatternBank_);
        if (bank == nullptr || bank->records.empty()) {
            setFaceError(state, 120, "TXFACE PT1 has no parts: " + resource);
            return false;
        }
        const auto reference = bank->records.front();
        if (reference.fileIndex >= bank->files.size() ||
            reference.partIndex >= bank->files[reference.fileIndex].parts.size()) {
            setFaceError(state, 1, "TXFACE PT1 record 0 is invalid: " + resource);
            return false;
        }
        writeVariable(state, "PM2_PICTUER_NUM", 0);
        // PT_FACE sets NUM=0 and invokes C1PATPTX.  The first part must be a
        // drawable image record; a mask-only/end/binary record is an original
        // data error, not a reason to display a placeholder bitmap.
        const auto& part = bank->files[reference.fileIndex]
                               .parts[reference.partIndex];
        if (part.attribute != Pt1Attribute::Compressed &&
            part.attribute != Pt1Attribute::Uncompressed) {
            setFaceError(state, 1,
                         "TXFACE record 0 is not a drawable PT1 image: " +
                             resource);
            return false;
        }
        if (part.widthBytes == 0U || part.height == 0U ||
            !pt1ImagePixelAt(part, 0U, 0U)) {
            setFaceError(state, 1,
                         "TXFACE record 0 has invalid source planes: " + resource);
            return false;
        }

        const auto width = static_cast<int>(part.widthBytes) * 8;
        const auto height = static_cast<int>(part.height);
        if (width <= 0 || height <= 0) {
            setFaceError(state, 1, "TXFACE record 0 has invalid geometry: " + resource);
            return false;
        }

        RetailFaceState next;
        next.active = true;
        next.windowType = type;
        next.bank = 5; // KOSO4/PICTUER.ASM BNK_FACE EQU 5.
        next.record = 0;
        next.destinationXBytes = readVariable(state, textKey("FACE_X", type));
        next.destinationY = readVariable(state, textKey("FACE_Y", type));
        next.sourceXBytes = part.x;
        next.sourceY = part.y;
        next.width = width;
        next.height = height;
        next.compositionMode = 0; // FILE_INIT/C1PATEFC leaves normal PSET.
        next.layer = 1;
        next.resource = resource;
        next.sourceScript = state.sourceScript;
        next.sourceLine = state.sourceLine;
        next.indexedPixels.resize(static_cast<std::size_t>(width) *
                                  static_cast<std::size_t>(height));
        next.alpha.resize(next.indexedPixels.size());
        std::size_t visiblePixels = 0;
        bool maskApplied = false;
        for (int row = 0; row < height; ++row) {
            for (int column = 0; column < width; ++column) {
                const auto targetIndex = static_cast<std::size_t>(row) * width +
                                         static_cast<std::size_t>(column);
                const auto pixel = pt1ImagePixelAt(
                    part, static_cast<std::size_t>(column),
                    static_cast<std::size_t>(row));
                if (!pixel) {
                    setFaceError(state, 1,
                                 "TXFACE record 0 source read failed: " + resource);
                    return false;
                }
                next.indexedPixels[targetIndex] = *pixel;
                next.alpha[targetIndex] = 255U;
                ++visiblePixels;
            }
        }
        next.maskApplied = maskApplied;
        // PT_FACE performs FILE_INIT/C1PATCLR, C1PATLDA and PATTAN_PTX but
        // never installs a palette. It draws the PT1 indices through the
        // current page palette, so keep this state flag false.
        next.paletteApplied = false;
        face_ = std::move(next);
        (void)Pc98VideoWid::drawFace(video_.legacyWritePage(), face_);

        writeVariable(state, "PM2_TXFACE_ACTIVE", 1);
        writeVariable(state, "PM2_TXFACE_RASTERIZED", 1);
        writeVariable(state, "PM2_TXFACE_WINDOW", face_.windowType);
        writeVariable(state, "PM2_TXFACE_BANK", face_.bank);
        writeVariable(state, "PM2_TXFACE_RECORD", face_.record);
        writeVariable(state, "PM2_TXFACE_X", face_.destinationXBytes);
        writeVariable(state, "PM2_TXFACE_Y", face_.destinationY);
        writeVariable(state, "PM2_TXFACE_SOURCE_X", face_.sourceXBytes);
        writeVariable(state, "PM2_TXFACE_SOURCE_Y", face_.sourceY);
        writeVariable(state, "PM2_TXFACE_WIDTH", face_.width);
        writeVariable(state, "PM2_TXFACE_HEIGHT", face_.height);
        writeVariable(state, "PM2_TXFACE_MODE", face_.compositionMode);
        writeVariable(state, "PM2_TXFACE_LAYER", face_.layer);
        writeVariable(state, "PM2_TXFACE_MASK", face_.maskApplied ? 1 : 0);
        writeVariable(state, "PM2_TXFACE_PALETTE", face_.paletteApplied ? 1 : 0);
        writeVariable(state, "PM2_TXFACE_PIXEL_COUNT",
                      static_cast<std::int32_t>(face_.indexedPixels.size()));
        writeVariable(state, "PM2_TXFACE_VISIBLE_PIXELS",
                      static_cast<std::int32_t>(visiblePixels));
        writeVariable(state, "PM2_TXFACE_LAST_ERROR", 0);
        writeStringVariable(state, "PM2_TXFACE_LAST_ERROR_TEXT", {});
        writeStringVariable(state, "PM2_TXFACE_LAST_RESOURCE", face_.resource);
        writeStringVariable(state, "PM2_TXFACE_SOURCE_SCRIPT", face_.sourceScript);
        writeVariable(state, "PM2_TXFACE_SOURCE_LINE",
                      static_cast<std::int32_t>(face_.sourceLine));
        return true;
    } catch (const std::exception& error) {
        setFaceError(state, 120,
                     std::string("TXFACE load failed: ") + error.what());
        return false;
    }
}

bool Pc98ScriptSession::composeResourceSurface(
    PmBasicAbiState& state, std::string_view resource,
    std::vector<std::uint8_t>& pixels, std::vector<std::uint8_t>& alpha,
    int width, int height, std::size_t& changedPixels,
    int destinationX, int destinationY) {
    const auto logicalName = resolvePatternFilename(std::string(resource));
    if (logicalName.empty() || width <= 0 || height <= 0 ||
        pixels.size() != alpha.size() ||
        pixels.size() != static_cast<std::size_t>(width) *
                             static_cast<std::size_t>(height)) {
        setPatternError(state, 120, "invalid surface/resource in graphic composition");
        return false;
    }
    try {
        const auto bytes = provider_.resources().read(logicalName);
        const auto decoded = ClassicPt1Decoder::decode(bytes, logicalName);
        if (decoded.image.width == 0 || decoded.image.height == 0 ||
            decoded.image.pixels.size() != decoded.image.alpha.size()) {
            setPatternError(state, 1,
                            "graphic PT1 has no drawable image: " + logicalName);
            return false;
        }
        for (int row = 0; row < static_cast<int>(decoded.image.height); ++row) {
            const int targetY = destinationY + row;
            if (targetY < 0 || targetY >= height) continue;
            for (int column = 0; column < static_cast<int>(decoded.image.width); ++column) {
                const int targetX = destinationX + column;
                if (targetX < 0 || targetX >= width) continue;
                const auto sourceIndex = static_cast<std::size_t>(row) *
                                             decoded.image.width +
                                         static_cast<std::size_t>(column);
                const auto targetIndex = static_cast<std::size_t>(targetY) *
                                             static_cast<std::size_t>(width) +
                                         static_cast<std::size_t>(targetX);
                const auto value = static_cast<std::uint8_t>(decoded.image.pixels[sourceIndex] & 0x0fU);
                if (decoded.image.alpha[sourceIndex] == 0U) {
                    if (value == 0U) continue;
                    pixels[targetIndex] |= value; // MASK_PTX: AND mask, then OR planes
                } else {
                    pixels[targetIndex] = value;
                }
                alpha[targetIndex] = 255U;
                ++changedPixels;
            }
        }
        return true;
    } catch (const std::exception& error) {
        setPatternError(state, 120,
                        std::string("graphic PT1 load failed for ") +
                            logicalName + ": " + error.what());
        return false;
    }
}

bool Pc98ScriptSession::loadEventSurface(PmBasicAbiState& state,
                                              std::string_view resource) {
    // WIDIVENT -> WID_FRAME_IVENT_SMALL/LARGE -> PT_MINI_FRAME.
    // The frame uses NOWLOAD_BANK and DECSTR's shared decimal scratch.
    const auto frameNumber = event_.windowType == 0 ? 4 : 3;
    const auto frameName = event_.windowType == 0 ? "FRM04.PT1" : "FRM03.PT1";
    selectedPatternBank_ = event_.diskBank;
    video_.legacyWritePage().selectedBank = selectedPatternBank_;
    writeVariable(state, "PM2_PTBK_BANK", selectedPatternBank_);
    if (state.callOrigin == PmBasicAbiCallOrigin::Source && state.writeStringVariable)
        state.writeStringVariable("__PM2_VALSTR", asm98::decimalBufferWrites(
            static_cast<std::uint16_t>(frameNumber), asm98::DecimalBufferMode::Raw));
    auto drawState = state; // WWIVENT does not publish CPU registers to REG_*.
    if (!loadGeneratedPattern(drawState, frameName, false))
        throw Error(std::string("WWIVENT required frame load failed: ") + frameName);
    drawState.ax = event_.xBytes - 2;
    drawState.bx = event_.y - 8;
    drawState.cx = 0;
    writeVariable(state, "PM2_PICTUER_NUM", 0);
    blitPattern(drawState, false, false, 0);

    // PICLOAD reads saved FLNM (the original SI pointer) AFTER the frame.
    std::string name(resource);
    if (state.callOrigin == PmBasicAbiCallOrigin::Source) {
        if (!state.readGuestString) throw Error("WWIVENT requires guest DATA");
        name = state.readGuestString(static_cast<std::uint16_t>(state.si));
    }
    const auto logicalName = resolvePatternFilename(name);
    if (logicalName.empty()) throw Error("WWIVENT event resource is empty");
    if (!loadGeneratedPattern(drawState, logicalName, false))
        throw Error("WWIVENT PICLOAD failed: " + logicalName);
    // PT_PATTERN_LD writes the shared PICTUER LOADPAT_BANKNUM.
    writeVariable(state, "PM2_PICTUER_LOAD_BANK", event_.diskBank);
    // PT_PATTERN_PUT selects record zero, not a flattened PT1 preview.
    const auto* bank = findPatternBank(selectedPatternBank_);
    if (!bank || bank->records.empty())
        throw Error("WWIVENT PICLOAD has no record zero: " + logicalName);
    const auto ref = bank->records.front();
    const auto& part = bank->files.at(ref.fileIndex).parts.at(ref.partIndex);
    if (!pt1ImagePixelAt(part, 0, 0))
        throw Error("WWIVENT record zero is not drawable: " + logicalName);
    const auto widthBytes = static_cast<int>(part.widthBytes);
    const auto height = static_cast<int>(part.height);
    // Keep the window table dimensions independent of record dimensions.
    event_.record = 0;
    event_.resource = logicalName;
    event_.sourceScript = state.sourceScript;
    event_.sourceLine = state.sourceLine;
    event_.indexedPixels.resize(static_cast<std::size_t>(widthBytes) * 8U * height);
    event_.alpha.assign(event_.indexedPixels.size(), 255U);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < widthBytes * 8; ++x)
            event_.indexedPixels[static_cast<std::size_t>(y) * widthBytes * 8U + x] =
                *pt1ImagePixelAt(part, x, y);
    drawState.ax = event_.xBytes;
    drawState.bx = event_.y;
    drawState.cx = 0;
    writeVariable(state, "PM2_PICTUER_NUM", 0);
    blitPattern(drawState, false, false, 0);
    event_.sourceRasterized = true;
    event_.active = true;

    const auto visible = static_cast<std::int32_t>(std::count_if(
        event_.alpha.begin(), event_.alpha.end(),
        [](std::uint8_t alpha) { return alpha != 0U; }));
    writeVariable(state, "PM2_EVENT_ACTIVE", 1);
    writeVariable(state, "PM2_EVENT_X", event_.xBytes);
    writeVariable(state, "PM2_EVENT_Y", event_.y);
    writeVariable(state, "PM2_EVENT_WIDTH", event_.widthBytes);
    writeVariable(state, "PM2_EVENT_HEIGHT", event_.height);
    writeVariable(state, "PM2_EVENT_RECORD", event_.record);
    writeVariable(state, "PM2_EVENT_PIXEL_COUNT",
                  static_cast<std::int32_t>(event_.indexedPixels.size()));
    writeVariable(state, "PM2_EVENT_VISIBLE_PIXELS", visible);
    writeStringVariable(state, "PM2_EVENT_LAST_RESOURCE", event_.resource);
    writeStringVariable(state, "PM2_EVENT_SOURCE_SCRIPT", event_.sourceScript);
    writeVariable(state, "PM2_EVENT_SOURCE_LINE",
                  static_cast<std::int32_t>(event_.sourceLine));
    return true;
}

bool Pc98ScriptSession::captureAnimeSmallWindowBackup() {
    constexpr int kSourceXBytes = 3;
    constexpr int kSourceY = 192;
    constexpr int kDestinationY = 200;
    constexpr int kWidthBytes = 42;
    constexpr int kHeight = 144;
    constexpr std::size_t kPagePixels = 640U * 400U;
    if (anime_.windowType != 0) return false;
    const auto& page = video_.legacyWritePage().indexedPixels;
    if (page.size() != kPagePixels) return false;

    auto backup = indexedAraSurface(video_, Pc98Ara::Ara002);
    for (int row = 0; row < kHeight; ++row) {
        const auto sourceRow = static_cast<std::size_t>(kSourceY + row) * 640U +
                               static_cast<std::size_t>(kSourceXBytes * 8);
        for (int x = 0; x < kWidthBytes * 8; ++x) {
            backup.setPixel(Pc98PixelX{static_cast<std::uint32_t>(x)},
                            static_cast<std::uint32_t>(kDestinationY + row),
                            page[sourceRow + static_cast<std::size_t>(x)]);
        }
    }
    return true;
}

void Pc98ScriptSession::restoreAnimeWindowBackup() {
    // WIDANIME::BACKLOAD: MOVEVR from BASE_XX2/BASE_YY2 to
    // WIDBAKXP/WIDBAKYP, with WIDBAKXL/WIDBAKYL. The geometry
    // is set by the last open (including OPEN_LOC), while BX selects ARA.
    const int destinationX = (anime_.xBytes - 1) * 8;
    const int destinationY = anime_.y - 8;
    const int width = (anime_.widthBytes + 2) * 8;
    const int height = anime_.height + 16;
    const int sourceY = anime_.openedWindowType == 0 ? 200 : 0;
    const auto backup = animeIndexedAraSurface(video_, anime_.windowType);
    auto& page = video_.legacyWritePage();
    if (page.indexedPixels.size() != 640U * 400U || width <= 0 || height <= 0 ||
        width > static_cast<int>(backup.width()) ||
        sourceY + height > static_cast<int>(backup.height())) {
        throw Error("WWANIME BACKLOAD source/target is invalid");
    }
    // Keep writes within the visible host raster for invalid/offscreen coordinates.
    for (int row = 0; row < height; ++row) {
        const int y = destinationY + row;
        if (y < 0 || y >= 400) continue;
        for (int x = 0; x < width; ++x) {
            const int dx = destinationX + x;
            if (dx < 0 || dx >= 640) continue;
            page.indexedPixels[static_cast<std::size_t>(y) * 640U + dx] =
                backup.pixelAt(Pc98PixelX{static_cast<std::uint32_t>(x)},
                               static_cast<std::uint32_t>(sourceY + row));
        }
    }
}

static std::string sourcePatternName(std::string name);

bool Pc98ScriptSession::loadAnimePattern(PmBasicAbiState& state,
                                         std::int32_t bankNumber,
                                         std::string_view resource,
                                         bool append) {
    if (!validPatternBank(bankNumber)) {
        setPatternError(state, 121, "WWANIME pattern bank is outside BNKNUM tables");
        return false;
    }
    selectedPatternBank_ = bankNumber;
    video_.legacyWritePage().selectedBank = bankNumber;
    writeVariable(state,"PM2_PTBK_BANK",bankNumber);
    auto& bank = patternBanks_[bankNumber];
    if (!append) {
        const auto generation = bank.generation;
        bank = {};
        bank.generation = generation == std::numeric_limits<std::uint64_t>::max() ? 1U : generation + 1U;
    }
    const auto logicalName = resolvePatternFilename(
        state.callOrigin == PmBasicAbiCallOrigin::Source ? sourcePatternName(std::string(resource))
                                                         : std::string(resource));
    if (logicalName.empty()) {
        setPatternError(state, 120, "WWANIME pattern resource is empty");
        return false;
    }
    try {
        const auto& resources = provider_.resources();
        std::optional<std::size_t> looseLimit;
        const auto location = resources.locate(logicalName);
        if (state.callOrigin == PmBasicAbiCallOrigin::Source && location &&
            location->archiveName.empty() && static_cast<std::size_t>(bankNumber) < kPt1BankCapacities.size()) {
            auto remaining = kPt1BankCapacities[static_cast<std::size_t>(bankNumber)];
            for (const auto& ref : bank.records) {
                const auto size = bank.files.at(ref.fileIndex).parts.at(ref.partIndex).recordSizeInBank();
                if (!size) throw Error("PT1 bank record has no encoded size");
                remaining -= std::min(remaining, *size);
            }
            looseLimit = remaining;
        }
        const auto bytes = resources.read(logicalName, looseLimit);
        if (bytes.empty() || (bytes.size() == 12U && bytes[0] == 0 && bytes[1] == 0 && bytes[10] == 0 && bytes[11] == 0)) {
            writeVariable(state, "PM2_PT_LAST_ERROR", 0);
            writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", {});
            writeStringVariable(state, "PM2_ANIME_PATTERN_RESOURCE", logicalName);
            return true;
        }
        auto decoded = ClassicPt1Decoder::decode(bytes, logicalName);
        if (decoded.parts.empty()) {
            setPatternError(state, 120, "WWANIME PT1 has no parts: " + logicalName);
            return false;
        }
        const auto fileIndex = bank.files.size();
        bank.files.push_back(std::move(decoded));
        bank.resources.push_back(logicalName);
        const auto& file = bank.files.back();
        for (std::size_t partIndex = 0; partIndex < file.parts.size(); ++partIndex) {
            bank.records.push_back(PatternRecord{fileIndex, partIndex});
        }
        anime_.bank = bankNumber;
        writeVariable(state, "PM2_ANIME_BANK", bankNumber);
        writeStringVariable(state, "PM2_ANIME_PATTERN_RESOURCE", logicalName);
        writeVariable(state, "PM2_PT_LAST_ERROR", 0);
        writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", {});
        return true;
    } catch (const std::exception& error) {
        setPatternError(state, 120,
                        std::string("WWANIME PT1 load failed: ") + error.what());
        return false;
    }
}

bool Pc98ScriptSession::blitAnimePattern(PmBasicAbiState& state,
                                         std::int32_t bankNumber,
                                         std::int32_t xBytes,
                                         std::int32_t y,
                                         std::int32_t requestedRecord,
                                         bool offsetByRecordOrigin) {
    // PICTUER::MASK_PTX/MASK_PTF call C1PATPXM/PFM for NUM,
    // then C1PATPTX/PTF for NUM+1, irrespective of the first return.
    // Each lookup uses the bank record table, not adjacent entries in a
    // decoded host file. A non-mask is a no-op in the mask command; a
    // non-image is a no-op in the image command. Missing records return
    // internally without aborting WIDANIME (retain the host diagnostic).
    writeVariable(state, "PM2_PICTUER_NUM", static_cast<std::uint16_t>(requestedRecord));
    if (validPatternBank(bankNumber)) {
        selectedPatternBank_ = bankNumber;
        video_.legacyWritePage().selectedBank = bankNumber;
        writeVariable(state,"PM2_PTBK_BANK",bankNumber);
    }
    const auto* bank = findPatternBank(bankNumber);
    bool invalidReference = false;
    std::string resourceName;
    const auto lookup = [&](std::int64_t number) -> const Pt1Part* {
        if (!bank || number < 0 || static_cast<std::uint64_t>(number) >= bank->records.size()) {
            setPatternOperationError(state, "WWANIME pattern record is outside bank");
            return nullptr;
        }
        const auto ref = bank->records[static_cast<std::size_t>(number)];
        if (ref.fileIndex >= bank->files.size() || ref.fileIndex >= bank->resources.size() ||
            ref.partIndex >= bank->files[ref.fileIndex].parts.size()) {
            invalidReference = true;
            setPatternOperationError(state, "WWANIME pattern reference is invalid");
            return nullptr;
        }
        if (resourceName.empty()) resourceName = bank->resources[ref.fileIndex];
        return &bank->files[ref.fileIndex].parts[ref.partIndex];
    };
    // MASK_PTX/MASK_PTF: MOV CX,NUM and INC CX wrap at 16 bits.
    const auto number = static_cast<std::uint16_t>(requestedRecord);
    const auto* mask = lookup(number);
    const auto* image = lookup(static_cast<std::uint16_t>(number + 1U));
    if (invalidReference) return false;
    const auto workSurface = animeIndexedAraSurface(video_, anime_.windowType);
    const auto kWidth = static_cast<int>(workSurface.width());
    const auto kHeight = static_cast<int>(workSurface.height());
    constexpr std::size_t kPixels = 640U * 400U;
    if (anime_.workingPixels.size() != kPixels || anime_.workingAlpha.size() != kPixels) {
        anime_.workingPixels.assign(kPixels, 0U);
        anime_.workingAlpha.assign(kPixels, 0U);
    }
    const auto geometry = animeWorkGeometry(anime_.openedWindowType);
    std::size_t changed = 0;
    const auto draw = [&](const Pt1Part& part, bool maskPass) {
        const auto originX = offsetByRecordOrigin ? part.x : 0;
        const auto originY = offsetByRecordOrigin ? part.y : 0;
        const auto destination = toGraphPixelPoint(
            {xBytes + originX + geometry.baseXBytes, y + originY + geometry.baseY});
        if (!destination || !part.widthBytes || !part.height) {
            setPatternOperationError(state, "WWANIME invalid destination or part dimensions");
            return false;
        }
        for (int row = 0; row < part.height; ++row) {
            const auto dy = static_cast<std::int64_t>(destination->yScanline) + row;
            if (dy < 0 || dy >= kHeight) continue;
            for (int col = 0; col < part.widthBytes * 8; ++col) {
                const auto dx = static_cast<std::int64_t>(destination->xPixels) + col;
                if (dx < 0 || dx >= kWidth) continue;
                const auto at = static_cast<std::size_t>(dy) * 640U + static_cast<std::size_t>(dx);
                if (maskPass) {
                    const auto keep = pt1MaskKeepsDestinationAt(part, col, row);
                    if (!keep) {
                        setPatternOperationError(state, "WWANIME mask source read failed");
                        return false;
                    }
                    if (*keep) continue;
                    anime_.workingPixels[at] = 0U;
                } else {
                    const auto pixel = pt1ImagePixelAt(part, col, row);
                    if (!pixel) {
                        setPatternOperationError(state, "WWANIME image source plane read failed");
                        return false;
                    }
                    // C1PATPTX/PTF: attr 2 follows PRSOPE=1 (OR), but
                    // attr 1 directly calls VRMPT (normal uncompressed PUT).
                    if (part.attribute == Pt1Attribute::Compressed) {
                        if (*pixel == 0U) continue;
                        anime_.workingPixels[at] |= *pixel;
                    } else {
                        anime_.workingPixels[at] = *pixel;
                    }
                }
                anime_.workingAlpha[at] = 255U;
                ++changed;
            }
        }
        return true;
    };
    if (mask && mask->attribute == Pt1Attribute::Mask && !draw(*mask, true)) return false;
    if (image && (image->attribute == Pt1Attribute::Compressed ||
                  image->attribute == Pt1Attribute::Uncompressed) && !draw(*image, false)) return false;

    anime_.bank = bankNumber;
    anime_.lastPatternXBytes = xBytes;
    anime_.lastPatternY = y;
    anime_.lastPatternRecord = requestedRecord;
    anime_.sourceScript = state.sourceScript;
    anime_.sourceLine = state.sourceLine;
    writeVariable(state, "PM2_ANIME_PATTERN_X", xBytes);
    writeVariable(state, "PM2_ANIME_PATTERN_Y", y);
    writeVariable(state, "PM2_ANIME_PATTERN_RECORD", requestedRecord);
    writeVariable(state, "PM2_ANIME_PATTERN_PIXELS", static_cast<std::int32_t>(changed));
    writeStringVariable(state, "PM2_ANIME_PATTERN_RESOURCE", resourceName);
    return true;
}

void Pc98ScriptSession::resetAnimeWorkingFrame(std::int32_t bankNumber) {
    constexpr std::size_t kPixels = 640U * 400U;
    if (anime_.workingAlpha.size() != kPixels)
        anime_.workingAlpha.assign(kPixels, 0U);

    // WIDANIME::PUTBG sets C1PLSVIW from MOVOFS/MOVSIZ before
    // drawing pattern zero. Preserve virtual VRAM outside that clip.
    const auto geometry = animeWorkGeometry(anime_.openedWindowType);
    const int left = std::max(0, anime_.cropXBytes) * 8;
    const int top = std::max(0, anime_.cropY);
    auto surface = animeIndexedAraSurface(video_, anime_.windowType);
    // PT_PATTERN_PUT selects LOADPAT_BANKNUM, not a hard-coded bank zero.
    const auto* bank = findPatternBank(bankNumber);
    if (!bank || bank->records.empty()) return;
    const auto ref = bank->records.front();
    if (ref.fileIndex >= bank->files.size()) return;
    const auto& file = bank->files[ref.fileIndex];
    if (ref.partIndex >= file.parts.size()) return;
    const auto& part = file.parts[ref.partIndex];
    if (part.attribute != Pt1Attribute::Compressed &&
        part.attribute != Pt1Attribute::Uncompressed) return;
    // PARTST::C1PATPTX sends attribute 1 directly to VRMPT; only
    // compressed attribute 2 goes through OFSUNPLS and FLAGPUTVIEW.
    const bool raw = part.attribute == Pt1Attribute::Uncompressed;
    const int sourceLeft = raw ? 0 : left;
    const int sourceTop = raw ? 0 : top;
    const int right = std::min({raw ? static_cast<int>(part.widthBytes) * 8
                                    : left + std::max(0, anime_.cropWidthBytes) * 8,
                                static_cast<int>(part.widthBytes) * 8,
                                static_cast<int>(surface.width()) - geometry.baseXBytes * 8 - (raw ? left : 0)});
    const int bottom = std::min({raw ? static_cast<int>(part.height)
                                     : top + std::max(0, anime_.cropHeight),
                                 static_cast<int>(part.height),
                                 static_cast<int>(surface.height()) - geometry.baseY - (raw ? top : 0)});
    for (int row = sourceTop; row < bottom; ++row) {
        for (int x = sourceLeft; x < right; ++x) {
            const auto pixel = pt1ImagePixelAt(part, x, row);
            if (!pixel) continue;
            const auto px = geometry.baseXBytes * 8 + x + (raw ? left : 0);
            const auto py = geometry.baseY + row + (raw ? top : 0);
            surface.setPixel(Pc98PixelX{static_cast<std::uint32_t>(px)},
                             static_cast<std::uint32_t>(py), *pixel);
            anime_.workingAlpha[static_cast<std::size_t>(py) * 640U + px] = 255U;
        }
    }
}

void Pc98ScriptSession::presentAnimeCrop() {
    const int outputWidth = std::max(0, anime_.widthBytes) * 8;
    const int outputHeight = std::max(0, anime_.height);
    const auto outputPixels = static_cast<std::size_t>(outputWidth) *
                              static_cast<std::size_t>(outputHeight);
    anime_.presentedPixels.assign(outputPixels, 0U);
    anime_.presentedAlpha.assign(outputPixels, 0U);
    if (outputWidth == 0 || outputHeight == 0) return;
    // WIDANIME::V2TOCRTCOPY copies BASE+MOVOFS to WIDIVE+MOVOFS.
    // Use a crop-sized opaque raster (zero is a real hardware color), not
    // a window-sized zero-filled buffer which erases untouched CRT pixels.
    const auto geometry = animeWorkGeometry(anime_.openedWindowType);
    const int ox = std::max(0, anime_.cropXBytes) * 8;
    const int oy = std::max(0, anime_.cropY);
    const int sourceLeft = geometry.baseXBytes * 8 + ox;
    const int sourceTop = geometry.baseY + oy;
    const auto workSurface = animeIndexedAraSurface(video_, anime_.windowType);
    const int copyWidth = std::min(std::max(0, anime_.cropWidthBytes) * 8,
                                   static_cast<int>(workSurface.width()) - sourceLeft);
    const int copyHeight = std::min(std::max(0, anime_.cropHeight),
                                    static_cast<int>(workSurface.height()) - sourceTop);
    if (copyWidth <= 0 || copyHeight <= 0) return;
    RetailFaceState published;
    published.active = true;
    published.destinationXBytes = anime_.xBytes + ox / 8;
    published.destinationY = anime_.y + oy;
    published.width = copyWidth;
    published.height = copyHeight;
    published.resource = anime_.backgroundResource;
    published.indexedPixels.resize(static_cast<std::size_t>(copyWidth) * copyHeight);
    published.alpha.assign(published.indexedPixels.size(), 255U);
    // MOVEVR reads ARA here. Do not flush an indexed mirror back into it.
    const auto& pixels = workSurface.pixels();
    for (int row = 0; row < copyHeight; ++row) {
        for (int column = 0; column < copyWidth; ++column) {
            const auto source = static_cast<std::size_t>(sourceTop + row) *
                                workSurface.width() + sourceLeft + column;
            const auto color = pixels[source];
            published.indexedPixels[static_cast<std::size_t>(row) * copyWidth + column] = color;
            if (oy + row < outputHeight && ox + column < outputWidth) {
                const auto target = static_cast<std::size_t>(oy + row) * outputWidth + ox + column;
                anime_.presentedPixels[target] = color;
                anime_.presentedAlpha[target] = 255U;
            }
        }
    }
    (void)Pc98VideoWid::drawFace(video_.legacyWritePage(), published);
}

void Pc98ScriptSession::copyAnimeWorkingRect(std::int32_t sourceXBytes,
                                             std::int32_t sourceY,
                                             std::int32_t destinationXBytes,
                                             std::int32_t destinationY,
                                             std::int32_t widthBytes,
                                             std::int32_t height) {
    if (widthBytes <= 0 || height <= 0 ||
        anime_.workingPixels.size() != 640U * 400U ||
        anime_.workingAlpha.size() != 640U * 400U) return;
    const auto workSurface = animeIndexedAraSurface(video_, anime_.windowType);
    const auto geometry = animeWorkGeometry(anime_.openedWindowType);
    sourceXBytes += geometry.baseXBytes;
    sourceY += geometry.baseY;
    destinationXBytes += geometry.baseXBytes;
    destinationY += geometry.baseY;
    const int workWidth = static_cast<int>(workSurface.width());
    const int workHeight = static_cast<int>(workSurface.height());
    const int workWidthBytes = workWidth / 8;
    const auto planes = video_.araPlaneViews(animeAra(anime_.windowType));
    const auto sourceRight = static_cast<std::int64_t>(sourceXBytes) + widthBytes;
    const auto destinationRight =
        static_cast<std::int64_t>(destinationXBytes) + widthBytes;
    const auto sourceBottom = static_cast<std::int64_t>(sourceY) + height;
    const auto destinationBottom = static_cast<std::int64_t>(destinationY) + height;
    const bool wholeRectangleFits = sourceXBytes >= 0 && destinationXBytes >= 0 &&
        sourceY >= 0 && destinationY >= 0 &&
        sourceRight <= workWidthBytes && destinationRight <= workWidthBytes &&
        sourceBottom <= workHeight && destinationBottom <= workHeight;
    // Compute the intersection in source byte/row offsets once and reuse it
    // for both the planar bytes and the compatibility alpha projection.
    const auto firstColumn = std::max<std::int64_t>(
        {0, -static_cast<std::int64_t>(sourceXBytes),
         -static_cast<std::int64_t>(destinationXBytes)});
    const auto lastColumn = std::min<std::int64_t>(
        {widthBytes,
         static_cast<std::int64_t>(workWidthBytes) - sourceXBytes,
         static_cast<std::int64_t>(workWidthBytes) - destinationXBytes});
    const auto firstRow = std::max<std::int64_t>(
        {0, -static_cast<std::int64_t>(sourceY),
         -static_cast<std::int64_t>(destinationY)});
    const auto lastRow = std::min<std::int64_t>(
        {height, static_cast<std::int64_t>(workHeight) - sourceY,
         static_cast<std::int64_t>(workHeight) - destinationY});
    if (wholeRectangleFits) {
        copyForwardPlanar(
            planes, planes, static_cast<std::uint32_t>(sourceXBytes),
            static_cast<std::uint32_t>(sourceY),
            static_cast<std::uint32_t>(destinationXBytes),
            static_cast<std::uint32_t>(destinationY),
            static_cast<std::uint32_t>(widthBytes),
            static_cast<std::uint32_t>(height));
    } else if (firstColumn < lastColumn && firstRow < lastRow) {
        // Clip both rectangles before iterating. Script registers can request
        // a much larger rectangle than the ARA view, so walking the original
        // dimensions could overflow a signed loop counter or take billions
        // of no-op iterations. These offsets keep the original forward order.
        for (auto row = firstRow; row < lastRow; ++row) {
            const auto sy = static_cast<std::uint32_t>(
                static_cast<std::int64_t>(sourceY) + row);
            const auto dy = static_cast<std::uint32_t>(
                static_cast<std::int64_t>(destinationY) + row);
            for (std::size_t plane = 0; plane < planes.size(); ++plane) {
                for (auto column = firstColumn; column < lastColumn; ++column) {
                    const auto sx = static_cast<std::uint32_t>(
                        static_cast<std::int64_t>(sourceXBytes) + column);
                    const auto dx = static_cast<std::uint32_t>(
                        static_cast<std::int64_t>(destinationXBytes) + column);
                    const auto value = planes[plane].read(sx, sy);
                    planes[plane].write(dx, dy, value);
                }
            }
        }
    }

    // Alpha keeps snapshot semantics, but only destination pixels that can
    // land on the shared source page need temporary storage. A caller can
    // pass very large register values, so allocating widthBytes * height is
    // unsafe. The common byte/row intersection is bounded by the ARA view.
    if (firstColumn < lastColumn && firstRow < lastRow) {
        const auto alphaWidth = static_cast<std::size_t>(
            lastColumn - firstColumn) * 8U;
        const auto alphaHeight = static_cast<std::size_t>(lastRow - firstRow);
        std::vector<std::uint8_t> alpha(alphaWidth * alphaHeight, 0U);
        const auto sourceLeftPixels =
            (static_cast<std::int64_t>(sourceXBytes) + firstColumn) * 8;
        const auto destinationLeftPixels =
            (static_cast<std::int64_t>(destinationXBytes) + firstColumn) * 8;
        for (auto row = firstRow; row < lastRow; ++row) {
            const auto sy = static_cast<std::uint32_t>(
                static_cast<std::int64_t>(sourceY) + row);
            for (std::size_t column = 0; column < alphaWidth; ++column) {
                const auto sx = static_cast<std::uint32_t>(
                    sourceLeftPixels + static_cast<std::int64_t>(column));
                const auto source = static_cast<std::size_t>(sy) * 640U +
                                    sx;
                const auto temp = static_cast<std::size_t>(row - firstRow) *
                                      alphaWidth + column;
                alpha[temp] = anime_.workingAlpha[source];
            }
        }
        for (auto row = firstRow; row < lastRow; ++row) {
            const auto dy = static_cast<std::uint32_t>(
                static_cast<std::int64_t>(destinationY) + row);
            for (std::size_t column = 0; column < alphaWidth; ++column) {
                const auto dx = static_cast<std::uint32_t>(
                    destinationLeftPixels + static_cast<std::int64_t>(column));
                const auto target = static_cast<std::size_t>(dy) * 640U + dx;
                const auto temp = static_cast<std::size_t>(row - firstRow) *
                                      alphaWidth + column;
                anime_.workingAlpha[target] = alpha[temp];
            }
        }
    }
}

bool Pc98ScriptSession::ensureRpgCalendarBank(PmBasicAbiState& state) {
    // PT_P_UNIT calls PT_CLEND_LD when the indexed resource bank is not
    // already populated. The retail source order places FXUNIT at record 60.
    selectedPatternBank_ = 15;
    const auto* bank = findPatternBank(15);
    const bool hasRetailUnit = bank != nullptr && bank->records.size() > 60U &&
        bank->records[60].fileIndex < bank->files.size() &&
        bank->records[60].partIndex <
            bank->files[bank->records[60].fileIndex].parts.size() &&
        bank->resources[bank->records[60].fileIndex] == "FXUNIT.PT1";
    if (!hasRetailUnit) {
        constexpr std::array<std::string_view, 9> resources{
            "FXCLND.PT1", "FXBIGN.PT1", "FXMONTH.PT1", "FXWEEK.PT1",
            "FXNUM.PT1", "FXCOVER.PT1", "FXBLOOD.PT1", "FXMIDN.PT1",
            "FXUNIT.PT1"};
        for (std::size_t i = 0; i < resources.size(); ++i) {
            if (!loadGeneratedPattern(state, std::string(resources[i]),
                                      i != 0U)) return false;
        }
        bank = findPatternBank(15);
        if (bank == nullptr || bank->records.size() <= 60U ||
            bank->resources[bank->records[60].fileIndex] != "FXUNIT.PT1") {
            setPatternOperationError(state,
                                     "PT_CLEND_LD did not place FXUNIT at record 60");
            return false;
        }
    }
    return true;
}

// KOSO/BBCTOOL3.ASM CLENDER(1/2) -> WIDCLEN_SET/SHOW ->
// KOSO4/PICTUER.ASM PT_CLEND_FRM/YEAR/MONTH/WEEK/DAY.
// All coordinates are *graph bytes* in X and scanlines in Y, relative to
// PT_CLEND_LOC (CLENDER(6,x,y)). The PT1 bank order is source-owned:
// FXCLND=0, FXBIGN=1..10, FXMONTH=11..22, FXWEEK=23..29, FXNUM=30..39.
bool Pc98ScriptSession::paintSourceCalendar(PmBasicAbiState& state,
                                             bool includeFrame) {
    if (!findPatternBank(15) && !ensureRpgCalendarBank(state)) return false;
    const auto savedDisplay = video_.displayPage();
    const auto savedWrite = video_.writePage();
    const auto savedAx = state.ax, savedBx = state.bx, savedCx = state.cx;
    auto savedArguments = state.stringArguments;
    const int baseX = readVariable(state, "PM2_CALENDAR_X");
    const int baseY = readVariable(state, "PM2_CALENDAR_Y");
    const int year = readVariable(state, "VAL_YEAR");
    const int month = readVariable(state, "VAL_MONTH");
    const int day = readVariable(state, "VAL_DAY");
    const int week = readVariable(state, "VAL_WEEK");
    if (baseX < 0 || baseX > 62 || baseY < 0 || baseY > 320 ||
        year < 0 || year > 9999 || month < 1 || month > 12 ||
        day < 1 || day > 31 || week < 0 || week > 6) {
        setPatternOperationError(state, "CLENDER source rectangle/date out of bounds");
        return false;
    }
    selectedPatternBank_ = 15;
    patternDrawTarget_ = 0; // PT_CLEND_YEAR/MONTH/WEEK -> ID_GR_SET_VRM
    writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
    writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0); // PUT_NUMBER
    writeVariable(state, "PM2_PTBK_BANK", 15);
    video_.legacyWritePage().selectedBank = 15;
    bool success = true;
    const auto paint = [&](int record, int x, int y) {
        state.ax = x;
        state.bx = y;
        state.cx = record;
        writeVariable(state,"PM2_PICTUER_NUM",record);
        blitPattern(state, false, false, 0);
        return readVariable(state, "PM2_PT_LAST_ERROR") == 0;
    };
    const auto clearBox = [&](int xBytes, int y, int widthBytes, int height) {
        auto& surface = video_.legacyWritePage();
        for (int row = y; row < y + height; ++row) {
            if (row < 0 || row >= surface.height) continue;
            for (int column = xBytes * 8;
                 column < (xBytes + widthBytes) * 8; ++column) {
                if (column < 0 || column >= surface.width) continue;
                const auto at = static_cast<std::size_t>(row) *
                                    static_cast<std::size_t>(surface.width) +
                                static_cast<std::size_t>(column);
                surface.indexedPixels[at] = 0U;
                surface.alpha[at] = 255U;
            }
        }
        surface.active = true;
    };
    // WIDCLEN_DISP -> PICTUER.ASM PT_CLEND_* only programs the current
    // SSGR/ARAVRM page. Unlike WIDPROF_R_* it never calls VRM98NOW/VRM98WT to
    // mirror writes into the opposite page.
    video_.selectPages(savedDisplay, savedWrite);
    do {
        if (includeFrame && !paint(0, baseX, baseY)) { success = false; break; }
        // PT_CLEND_YEAR -> PUT_NUMBER -> BOXPAL(0) clears its fixed four-cell
        // field on every show, including leading cells omitted by STRZTS.
        clearBox(baseX + 7, baseY + 8, 4, 16);
        const auto yearText = std::to_string(year);
        for (int i = 0; i < 4; ++i) {
            const int leading = 4 - static_cast<int>(yearText.size());
            if (i < leading) continue; // PUT_NUMBER skips leading spaces.
            if (!paint(30 + yearText[static_cast<std::size_t>(i - leading)] - '0',
                       baseX + 7 + i, baseY + 8)) { success = false; break; }
        }
        if (!success) break;
        if (!paint(11 + month - 1, baseX + 1, baseY + 32) ||
            !paint(23 + week, baseX + 1, baseY + 56)) { success = false; break; }
        if (day >= 10) {
            if (!paint(1 + day / 10, baseX + 9, baseY + 32) ||
                !paint(1 + day % 10, baseX + 13, baseY + 32)) {
                success = false; break;
            }
        } else {
            // PICTUER.ASM PT_CLEND_DAY_4 -> BOXPAL(0), [x..x+7]
            // in graph bytes, [y..y+39] inclusive, then XX1 += 2.
            clearBox(baseX + 9, baseY + 32, 8, 40);
            if (!paint(1 + day, baseX + 11, baseY + 32)) {
                success = false; break;
            }
        }
        auto& surface = video_.legacyWritePage();
        surface.active = true;
        surface.sourceScript = state.sourceScript;
        surface.sourceLine = state.sourceLine;
        surface.destinationXBytes = 0;
        surface.destinationY = 0;
        surface.width = 640;
        surface.height = 400;
    } while (false);
    video_.selectPages(savedDisplay, savedWrite);
    // PICTUER leaves the calendar bank and real SSGR selected.
    state.ax = savedAx; state.bx = savedBx; state.cx = savedCx;
    state.stringArguments = std::move(savedArguments);
    if (success) {
        writeVariable(state, "PM2_CALENDAR_SOURCE_DRAWN", 1);
        writeVariable(state, "PM2_CALENDAR_SOURCE_YEAR", year);
        writeVariable(state, "PM2_CALENDAR_SOURCE_MONTH", month);
        writeVariable(state, "PM2_CALENDAR_SOURCE_DAY", day);
        writeVariable(state, "PM2_CALENDAR_SOURCE_WEEK", week);
    }
    return success;
}

bool Pc98ScriptSession::drawRpgFrameUnit(PmBasicAbiState& state,
                                         std::int32_t destinationY) {
    // PT_P_UNIT selects the existing bank; a live replacement must not be
    // silently rebuilt. Bootstrap only when this host has no bank yet.
    if (!findPatternBank(15) && !ensureRpgCalendarBank(state)) return false;
    patternDrawTarget_ = 0; // PT_P_UNIT -> ID_GR_SET_VRM
    writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
    selectedPatternBank_ = 15;
    writeVariable(state, "PM2_PTBK_BANK", 15);
    state.ax = 77;
    state.bx = destinationY;
    state.cx = 60;
    writeVariable(state,"PM2_PICTUER_NUM",60);
    blitPattern(state, false, false, 0);
    return readVariable(state, "PM2_PT_LAST_ERROR") == 0;
}

// KOSO4/PICTUER.ASM: BNK_YAJI = 13; PT_YAJI_LD calls FILE_INIT +
// C1PATLDA("FXYAJI").  WIDMUSYA.ASM MUSYA_AFTERCAMPLD (WWMUSYA 16)
// is the real script-to-ASM entry point.  This is not a host-drawn arrow.
bool Pc98ScriptSession::ensureMushaDirectionBank(PmBasicAbiState& state) {
    constexpr int kYajiBank = 13;
    const auto* bank = findPatternBank(kYajiBank);
    if (bank != nullptr && bank->records.size() == 10U &&
        bank->resources.size() == 1U &&
        bank->resources.front() == "FXYAJI.PT1") return true;
    if (!provider_.resources().has("FXYAJI.PT1")) {
        writeVariable(state, "PM2_MUSHA_DIRECTION_SOURCE", -1);
        return false; // A synthetic test root may not ship this retail PT1.
    }
    const auto previousBank = selectedPatternBank_;
    selectedPatternBank_ = kYajiBank;
    const bool loaded = loadGeneratedPattern(state, "FXYAJI.PT1", false);
    selectedPatternBank_ = previousBank;
    const auto* result = findPatternBank(kYajiBank);
    if (!loaded || result == nullptr || result->records.size() != 10U) {
        setPatternOperationError(state, "WIDDIRSL requires 10 FXYAJI records");
        writeVariable(state, "PM2_MUSHA_DIRECTION_SOURCE", -2);
        return false;
    }
    writeVariable(state, "PM2_MUSHA_DIRECTION_SOURCE", 1);
    return true;
}

// KOSO4/WIDPROF.ASM WIDPROF_SET/SHOW -> ALL_SHOW. PICTUER.ASM's PT_PROFILE_*
// routines are page writes: output belongs to the current SSGR/VRM page, not
// a later host-frame overlay. Keep the ASM order because the guardian icon is
// under its masked blood mark and health text clears its source box first.
bool Pc98ScriptSession::paintSourceProfileFields(
    PmBasicAbiState& state, std::int32_t& paintedParts) {
    const auto savedAx = state.ax;
    const auto savedBx = state.bx;
    const auto savedCx = state.cx;
    auto savedArguments = state.stringArguments;
    if (!findPatternBank(15) && !ensureRpgCalendarBank(state)) {
        state.ax = savedAx;
        state.bx = savedBx;
        state.cx = savedCx;
        state.stringArguments = std::move(savedArguments);
        return false;
    }
    selectedPatternBank_ = 15;
    patternDrawTarget_ = 0;
    writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
    writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
    writeVariable(state, "PM2_PTBK_BANK", 15);

    auto paintRecord = [&](int record, int xBytes, int y) {
        state.ax = xBytes;
        state.bx = y;
        state.cx = record;
        writeVariable(state,"PM2_PICTUER_NUM",record);
        blitPattern(state, false, false, 0);
        if (readVariable(state, "PM2_PT_LAST_ERROR") != 0) return false;
        ++paintedParts;
        return true;
    };
    auto clearBox = [&](int xBytes, int y, int widthBytes, int height) {
        auto& page = video_.legacyWritePage();
        for (int row = y; row < y + height; ++row) {
            if (row < 0 || row >= page.height) continue;
            for (int column = xBytes * 8;
                 column < (xBytes + widthBytes) * 8; ++column) {
                if (column < 0 || column >= page.width) continue;
                const auto at = static_cast<std::size_t>(row) *
                                    static_cast<std::size_t>(page.width) +
                                static_cast<std::size_t>(column);
                page.indexedPixels[at] = 0U;
                page.alpha[at] = 255U;
            }
        }
        page.active = true;
    };
    auto paintNumber = [&](int value, int digits, int xBytes, int y) {
        if (digits <= 0) {
            setPatternOperationError(state,
                "source profile number is outside PUT_NUMBER range");
            return false;
        }
        clearBox(xBytes, y, digits, 16); // PUT_NUMBER -> BOXPAL(0).
        auto text = std::to_string(value);
        if (text.size() > static_cast<std::size_t>(digits))
            text.erase(0, text.size() - static_cast<std::size_t>(digits));
        const int leftBlankCells = digits - static_cast<int>(text.size());
        for (std::size_t i = 0; i < text.size(); ++i) {
            const int cell = xBytes + leftBlankCells + static_cast<int>(i);
            if (text[i] == '-') {
                // PICTUER::PUT_NUMBER_MINUS: colour 3, 7 dots, 2 scanlines.
                auto& page = video_.legacyWritePage();
                for (int row = y + 6; row < y + 8; ++row)
                    for (int x = cell * 8; x < cell * 8 + 7; ++x) {
                        const auto at = static_cast<std::size_t>(row) * page.width + x;
                        page.indexedPixels[at] = 3; page.alpha[at] = 255;
                    }
                ++paintedParts;
            } else if (!paintRecord(30 + text[i] - '0', cell, y)) return false;
        }
        return true;
    };

    auto drawText = [&](std::string_view text, int xBytes, int y,
                        int widthBytes) {
        if (text.empty()) return true;
        if (pc98GlyphAtlas_ == nullptr) {
            auto atlas = std::make_shared<Pc98GlyphAtlas>();
            std::string fontError;
            std::filesystem::path font = "resources/pc98/FONT.BMP";
            if (const char* configured = std::getenv("PM2X_PC98_FONT");
                configured != nullptr && *configured != '\0')
                font = configured;
            if (!loadPc98JpnFontBmpFile(font.string(), *atlas, fontError)) {
                setPatternOperationError(state,
                    "WIDPROF VTX font: " + fontError);
                return false;
            }
            pc98GlyphAtlas_ = std::move(atlas);
        }
        const Pc98ByteRect clip{
            Pc98ByteX{static_cast<std::uint32_t>(xBytes)},
            static_cast<std::uint32_t>(y),
            static_cast<std::uint32_t>(widthBytes),
            static_cast<std::uint32_t>(std::min(16, 400 - y))};
        const auto raster = Pc98VideoWid::rasterizeVtxText(
            video_.legacyWritePage(), pc98GlyphAtlas_.get(), text, clip,
            xBytes, y, 0, 1, 16, 1, false, true, false);
        if (!raster.success) {
            setPatternOperationError(state,
                "WIDPROF VTXPOR: " + raster.diagnostic);
            return false;
        }
        paintedParts += raster.glyphsDrawn;
        return true;
    };
    auto paintCenteredName = [&](std::string_view text, int y) {
        int sourceBytes = 0;
        for (const auto byte : text) {
            if (sourceBytes == 256 ||
                static_cast<unsigned char>(byte) <= 0x20U) break;
            ++sourceBytes;
        }
        const auto remaining = static_cast<std::uint16_t>(
            Pc98MainRoomLayout::nativeProfileNameFieldBytes - sourceBytes);
        const int centeredOffsetBytes = remaining >> 1U;
        const int xBytes = Pc98MainRoomLayout::profileFrame.xBytes + 2 +
                           centeredOffsetBytes;
        return drawText(text, xBytes, y, 80 - xBytes);
    };
    Pc98VisualCatalog fallbackCatalog;
    const Pc98VisualCatalog* iconCatalog = pc98VisualCatalog_.get();
    if (iconCatalog == nullptr) {
        fallbackCatalog.loadItemIcons(provider_.resources());
        iconCatalog = &fallbackCatalog;
    }
    auto paintIcon = [&](int icon, int xBytes, int y, int coverRecord) {
        if (icon == 0) return paintRecord(40 + coverRecord, xBytes, y);
        const auto lookup = iconCatalog->itemIcon(icon);
        if (lookup.status != Pc98ItemIconLookupStatus::Available ||
            lookup.image == nullptr) {
            setPatternOperationError(state,
                "WIDPROF ICON_PUT " + std::to_string(icon) + ": " +
                    lookup.diagnostic);
            return false;
        }
        const auto& image = *lookup.image;
        const auto pixels = static_cast<std::size_t>(image.width) *
                            static_cast<std::size_t>(image.height);
        if (image.width <= 0 || image.height <= 0 ||
            image.indexedPixels.size() != pixels || image.alpha.size() != pixels) {
            setPatternOperationError(state,
                "WIDPROF ICON_PUT returned malformed PC-98 source pixels");
            return false;
        }
        auto& page = video_.legacyWritePage();
        for (int row = 0; row < image.height; ++row) {
            const int yPixel = y + row;
            if (yPixel < 0 || yPixel >= page.height) continue;
            for (int column = 0; column < image.width; ++column) {
                const auto source = static_cast<std::size_t>(row) *
                                        static_cast<std::size_t>(image.width) +
                                    static_cast<std::size_t>(column);
                if (image.alpha[source] == 0U) continue;
                const int xPixel = xBytes * 8 + column;
                if (xPixel < 0 || xPixel >= page.width) continue;
                const auto destination = static_cast<std::size_t>(yPixel) *
                                             static_cast<std::size_t>(page.width) +
                                         static_cast<std::size_t>(xPixel);
                page.indexedPixels[destination] =
                    static_cast<std::uint8_t>(image.indexedPixels[source] & 0x0fU);
                page.alpha[destination] = 255U;
            }
        }
        page.active = true;
        ++paintedParts;
        return true;
    };

    bool success = true;
    const auto firstName = readStringVariable(state, "NAME_FIRST");
    const auto familyName = readStringVariable(state, "NAME_FAMILY");
    const auto health = readStringVariable(state, "S_HEALTH_CARE");

    // PT_PROFILE_NAME sets VTXSIZ(0)/VTXCOL(1), then centers each source
    // byte string in its eight-graph-byte field before VTXPOR.
    success = paintCenteredName(firstName,
        Pc98MainRoomLayout::nativeProfileFirstName.yScanline);
    if (success) success = paintCenteredName(familyName,
        Pc98MainRoomLayout::nativeProfileFamilyName.yScanline);

    // PT_PROFILE_STAR -> ICON_PUT(88 + P_SYUGOSEI), then MASK_PTX over the
    // matching blood image record. Keep the mask as a separate AND pass.
    const auto guardian = readVariable(state, "P_SYUGOSEI");
    const auto blood = readVariable(state, "P_BLOOD");
    const auto star = Pc98MainRoomLayout::nativeProfileGuardianStar;
    if (success && (guardian < 0 || guardian > 9)) {
        setPatternOperationError(state,
            "WIDPROF PT_PROFILE_STAR guardian index is outside 0..9");
        success = false;
    }
    if (success) success = paintIcon(88 + guardian, star.xBytes, star.yScanline, 0);
    if (success && (blood < 0 || blood > 3)) {
        setPatternOperationError(state,
            "WIDPROF PT_PROFILE_STAR blood index is outside 0..3");
        success = false;
    }
    if (success) {
        state.ax = star.xBytes;
        state.bx = star.yScanline;
        state.cx = blood * 2 + 42;
        blitMaskedPattern(state, false);
        success = readVariable(state, "PM2_PT_LAST_ERROR") == 0;
        if (success) ++paintedParts;
    }

    // PT_PROFILE_HEALTH BOXes 16 graph bytes x 16 scanlines to palette zero.
    const auto healthAnchor = Pc98MainRoomLayout::nativeProfileHealth;
    if (success) {
        clearBox(healthAnchor.xBytes, healthAnchor.yScanline, 16, 16);
        success = drawText(health, healthAnchor.xBytes,
                           healthAnchor.yScanline, 16);
    }

    // PT_PROFILE_GOLD/PUT_NUMBER clear the fixed field before writing digits.
    const auto gold = readVariable(state, "GOLD_GIRL");
    const auto goldAnchor = Pc98MainRoomLayout::nativeProfileGold;
    if (success) success = paintNumber(gold, 7, goldAnchor.xBytes,
                                       goldAnchor.yScanline);
    const auto age = readVariable(state, "P_NENREI");
    const auto ageAnchor = Pc98MainRoomLayout::nativeProfileAge;
    if (success && (age < 0 || age > 99)) {
        setPatternOperationError(state,
            "WIDPROF PT_PROFILE_AGE is outside its two FXMIDN cells");
        success = false;
    }
    if (success) {
        success = paintRecord(50 + age / 10, ageAnchor.xBytes,
                              ageAnchor.yScanline) &&
                  paintRecord(50 + age % 10, ageAnchor.xBytes + 2,
                              ageAnchor.yScanline);
    }

    // PT_PROFILE_ARMS_ICON and PT_PROFILE_STATUS_ICON use five adjacent
    // four-byte cells. Empty gear/status slots select their own FXCOVER part.
    const auto iconRow = Pc98MainRoomLayout::nativeProfileIconRow;
    const std::array<int, 5> icons{
        readVariable(state, "EQUIP_ICON"),
        readVariable(state, "ARMS_ICON"),
        readVariable(state, "FLAG_BYOUKI") != 0 ? 102 : 0,
        readVariable(state, "FLAG_HIKOUKA") != 0 ? 101 : 0,
        readVariable(state, "FLAG_RENAI") != 0 ? 103 : 0};
    for (std::size_t i = 0; success && i < icons.size(); ++i) {
        const int xBytes = iconRow.xBytes +
            static_cast<int>(i) * Pc98MainRoomLayout::nativeProfileIconStepBytes;
        success = paintIcon(icons[i], xBytes, iconRow.yScanline,
                            i < 2U ? 0 : 1);
    }

    // PT_PROFILE_BODYSIZE -> PUT_NUMBER_100DIV. Each field clears its own
    // 2/3-byte area and draws the integer quotient from FXNUM.PT1.
    const std::array<int, 5> bodyValues{
        static_cast<std::uint16_t>(readVariable(state, "P_SHINCHO")) / 100,
        static_cast<std::uint16_t>(readVariable(state, "P_TAIJYU")) / 100,
        static_cast<std::uint16_t>(readVariable(state, "P_BUST")) / 100,
        static_cast<std::uint16_t>(readVariable(state, "P_WAIST")) / 100,
        static_cast<std::uint16_t>(readVariable(state, "P_HIP")) / 100};
    const auto bodyAnchor = Pc98MainRoomLayout::nativeProfileBodySize;
    for (std::size_t i = 0; success && i < bodyValues.size(); ++i) {
        success = paintNumber(
            bodyValues[i],
            Pc98MainRoomLayout::nativeProfileBodySizeWidths[i],
            bodyAnchor.xBytes +
                Pc98MainRoomLayout::nativeProfileBodySizeOffsetBytes[i],
            bodyAnchor.yScanline);
    }

    state.ax = savedAx;
    state.bx = savedBx;
    state.cx = savedCx;
    state.stringArguments = std::move(savedArguments);
    if (!success) return false;
    auto& page = video_.legacyWritePage();
    page.active = true;
    page.sourceScript = state.sourceScript;
    page.sourceLine = state.sourceLine;
    page.resource = "WIDPROF/ALL_SHOW";
    page.selectedBank = 15;
    page.mode = 0;
    page.record = -1;
    page.destinationXBytes = 0;
    page.destinationY = 0;
    page.width = 640;
    page.height = 400;
    page.fullScreen = std::all_of(page.alpha.begin(), page.alpha.end(),
        [](std::uint8_t value) { return value != 0U; });
    return true;
}

// KOSO4/WIDDIRSL.ASM WIDOPEN -> XPT_YAJI_PT -> PT_YAJI_PT.
// OFF selects indices 0..4; ON selects 5..9 (PICTUER.ASM:1283-1293).
// The part header holds the byte-X/scanline-Y destination.  Never scale Y,
// reuse video coordinates as pixel X, or recreate the art with host sprites.
// WIDDIRSL.ASM: BTN_ON / BTN_OFF select one original PT1 record for a
// cardinal button, or two cardinal records for diagonal selections 6..9.
// This source-owned blit does not interpret the game-world movement. The
// existing MushaRuntime independently decides whether a step is legal.
// A 0 selection is key released / no highlight; 5 is the camp button.

// KOSO4/WIDDIRSL.ASM WIDOPEN -> XPT_YAJI_PT -> PT_YAJI_PT.
// Record 0..4 is OFF, record 5..9 ON. The record header determines x/y;
// the comparison with the earlier selection avoids repainting untouched
// buttons. This matches BTN_OFF(previous), BTN_ON(next), including diagonal.
// WIDDIRSL_OPEN and NOW_CLOSE are input/window lifecycle operations, not
// synonyms for the child's RPG-mode bit. In particular a text pause can
// close the panel without changing the child mode.
bool Pc98ScriptSession::openMushaDirectionPanel(PmBasicAbiState& state) {
    constexpr auto mouseWait = "PM2_WIDDIRSL_OPEN_MOUSE_WAIT";
    if (!state.retryingPendingCall) {
        hostInput_.setKeyboardMouseEnabled(false);
        hostInput_.setMouseArea(512, 0, 639, 399);
        writeVariable(state, mouseWait, 0);
    }
    if (interactive_) {
        auto waitingForMouse = readVariable(state, mouseWait) != 0;
        if (!waitingForMouse && hostInput_.directionPanelKeysReleased()) {
            waitingForMouse = true;
            writeVariable(state, mouseWait, 1);
        }
        const auto& mouse = hostInput_.mouseState();
        if (!waitingForMouse || mouse.leftDown() || mouse.rightDown()) {
            state.yield = true;
            state.repeatOnYield = true;
            state.yieldReason = "WIDDIRSL release wait";
            return false;
        }
    }
    writeVariable(state, mouseWait, 0);
    hostInput_.clearMouseDirection();
    writeVariable(state, "PLEAN_MODE", 1); // PC-98 RPG mode uses both pages
    (void)paintMushaDirectionPanel(state, 0, true);
    writeVariable(state, "PM2_MUSHA_DIRECTION_SELECTION", 0);
    writeVariable(state, "FLAG_DIRSL_OPEN", 1);
    return true;
}

bool Pc98ScriptSession::closeMushaDirectionPanel(PmBasicAbiState& state) {
    if (readVariable(state, "FLAG_DIRSL_OPEN") == 0) return true;
    // WIDDIRSL_CLOSE's physical mouse release loop is commented out.
    // Only keyboard direction and buttons gate the close.
    if (interactive_ && !hostInput_.directionPanelKeysReleased()) {
        state.yield = true;
        state.repeatOnYield = true;
        state.yieldReason = "WIDDIRSL release wait";
        return false;
    }
    // WIDDIRSL_CLOSE stops the cursor before BTN_OFF.
    writeVariable(state, "PM2_SOURCE_MOUSE_CURSOR_ACTIVE", 0);
    if (readVariable(state, "PM2_MUSHA_DIRECTION_SELECTION") != 5) {
        (void)paintMushaDirectionPanel(state, 0, false);
        writeVariable(state, "PM2_MUSHA_DIRECTION_SELECTION", 0);
    }
    // Camp remains pressed until the next OPEN draws all OFF records.
    hostInput_.setKeyboardMouseEnabled(true);
    hostInput_.setMouseArea(0, 0, 639, 399);
    writeVariable(state, "FLAG_DIRSL_OPEN", 0);
    return true;
}

bool Pc98ScriptSession::paintMushaDirectionPanel(PmBasicAbiState& state,
                                                  int selected, bool fullRedraw) {
    if (selected < 0 || selected > 9) return false;
    if (!ensureMushaDirectionBank(state)) return false;
    const auto* bank = findPatternBank(13);
    if (bank == nullptr || bank->records.size() != 10U) return false;
    const int previous = fullRedraw ? 0 :
        std::clamp(readVariable(state, "PM2_MUSHA_DIRECTION_SELECTION"), 0, 9);
    const auto previousPressed = mushaDirectionPressedRecords(previous);
    const auto nextPressed = mushaDirectionPressedRecords(selected);
    const auto oldDisplay = video_.displayPage();
    const auto oldWrite = video_.writePage();
    const auto oldBank = selectedPatternBank_;
    const auto oldVirtual = patternDrawTarget_;
    const auto oldAx = state.ax, oldBx = state.bx, oldCx = state.cx;
    const auto oldDx = state.dx, oldSi = state.si, oldDi = state.di;
    const auto oldBp = state.bp;
    auto savedArguments = state.stringArguments;
    selectedPatternBank_ = 13;
    patternDrawTarget_ = false;
    bool success = true;
    const auto otherWrite = oldWrite == HardwarePage::Page0
        ? HardwarePage::Page1 : HardwarePage::Page0;
    const bool twoSides = readVariable(state, "PLEAN_MODE") == 1;
    const auto drawRecord = [&](int record) {
        writeVariable(state,"PM2_PICTUER_NUM",record); // PT_YAJI_PT
        const auto& index = bank->records[static_cast<std::size_t>(record)];
        if (index.fileIndex >= bank->files.size() ||
            index.partIndex >= bank->files[index.fileIndex].parts.size()) return false;
        const auto& part = bank->files[index.fileIndex].parts[index.partIndex];
        const auto draw = [&](HardwarePage page) {
            video_.selectPages(oldDisplay, page);
            state.ax = static_cast<std::int32_t>(part.x);
            state.bx = static_cast<std::int32_t>(part.y);
            state.cx = record;
            blitPattern(state, false, false, 0);
            return readVariable(state, "PM2_PT_LAST_ERROR") == 0;
        };
        // XPT_YAJI_PT: other write page first, then current page, per record.
        return (!twoSides || draw(otherWrite)) && draw(oldWrite);
    };
    // BTN_DUAL draws horizontal before vertical; BTN_OFF(previous) runs
    // completely before BTN_ON(next), including a shared diagonal button.
    const auto drawButtons = [&](const std::array<bool, 5>& pressed, int offset) {
        for (int button : {2, 3, 0, 1, 4}) {
            if (success && pressed[static_cast<std::size_t>(button)])
                success = drawRecord(button + offset);
        }
    };
    if (fullRedraw) {
        // WIDOPEN uses ascending OFF record order.
        for (int button = 0; button < 5 && success; ++button)
            success = drawRecord(button);
    } else if (previous != selected) {
        drawButtons(previousPressed, 0);
    }
    if (fullRedraw || previous != selected) drawButtons(nextPressed, 5);
    video_.selectPages(oldDisplay, oldWrite);
    selectedPatternBank_ = oldBank;
    patternDrawTarget_ = oldVirtual;
    state.ax = oldAx; state.bx = oldBx; state.cx = oldCx;
    state.dx = oldDx; state.si = oldSi; state.di = oldDi; state.bp = oldBp;
    state.stringArguments = std::move(savedArguments);
    writeVariable(state, "PM2_MUSHA_DIRECTION_VISIBLE", success ? 1 : -1);
    if (success) {
        writeVariable(state, "PM2_MUSHA_DIRECTION_RECORDS", 10);
        writeVariable(state, "PM2_MUSHA_DIRECTION_BANK", 13);
        writeVariable(state, "PM2_MUSHA_DIRECTION_SELECTION", selected);
    }
    return success;
}

bool Pc98ScriptSession::composeFrame(PmBasicAbiState& state,
                                     std::int32_t frameNumber) {
    if (frameNumber == 100) {
        state.ax = readVariable(state, "PM2_FRAME_NUMBER");
        return true;
    }

    // WID_FULL_FREAM updates the query word before PT_FRMFULL's bounds check.
    writeVariable(state, "PM2_FRAME_NUMBER", frameNumber);
    if (frameNumber != 1 && frameNumber != 2 && frameNumber != 50) return true;

    patternDrawTarget_ = false; // ID_GR_SET_VRM
    writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);

    if (frameNumber == 50) {
        // WID_FULL_FREAM.ASM does PT_FRMFULL(50) on the selected write page,
        // switches VRM98WT, repeats the same PT1 calls on the other page, and
        // restores VRM98WT. Replay that source path page by page so transparent
        // PT1 pixels keep each page's own backing art.
        const auto savedDisplayPage = video_.displayPage();
        const auto savedWritePage = video_.writePage();
        const auto otherWritePage = savedWritePage == HardwarePage::Page0
                                        ? HardwarePage::Page1
                                        : HardwarePage::Page0;
        const auto drawPageFrame = [&]() {
            // PT_FRMFULL(50) reloads only FXHPMP into BNK_NORMAL and performs
            // PATTAN_PUT(0), then draws PT_P_UNIT through BNK_CLEND record 60.
            selectedPatternBank_ = 0;
            writeVariable(state, "PM2_PTBK_BANK", 0);
            if (!loadGeneratedPattern(state, "FXHPMP.PT1", false)) return false;
            state.ax = 0;
            state.bx = 0;
            state.cx = 0;
            writeVariable(state,"PM2_PICTUER_NUM",0);
            blitPattern(state, false, true, 0);
            if (readVariable(state, "PM2_PT_LAST_ERROR") != 0) return false;
            // PT_FRMFULL ignores a missing unit record and returns;
            // WID_FULL_FREAM still repeats the frame on the other page.
            const bool unitOk = drawRpgFrameUnit(state);
            auto& page = video_.legacyWritePage();
            page.active = true;
            page.resource = "FXHPMP.PT1";
            page.sourceScript = state.sourceScript;
            page.sourceLine = state.sourceLine;
            return unitOk;
        };
        bool ok = true;
        for (const auto page : {savedWritePage, otherWritePage}) {
            video_.selectPages(savedDisplayPage, page);
            if (!drawPageFrame()) ok = false;
        }
        video_.selectPages(savedDisplayPage, savedWritePage);
        writeVariable(state, "PM2_FRAME_NUMBER", frameNumber);
        writeStringVariable(state, "PM2_PT_LAST_RESOURCE", video_.legacyWritePage().resource);
        return ok;
    }

    // PT_FRMFULL uses FRMNAMEL/R[BX-1]. The daughter-room middle
    // record is loaded third, then FILE_INIT replaces those records with
    // the painting. The RPG frame retains its three records in BNK_NORMAL.
    const std::array<const char*, 3> frameResources = frameNumber == 1
        ? std::array<const char*, 3>{"FRMMAINL.PT1", "FRMMAINR.PT1", "FRMMAINM.PT1"}
        : std::array<const char*, 3>{"FRMMSYAL.PT1", "FRMMSYAR.PT1", "FXHPMP.PT1"};
    selectedPatternBank_ = 0;
    writeVariable(state, "PM2_PTBK_BANK", 0);
    clearPattern(state);
    for (const auto* resource : frameResources) {
        if (!loadGeneratedPattern(state, resource, true)) return false;
    }
    std::int32_t changed = 0;
    for (std::int32_t record = 0; record < 3; ++record) {
        state.ax = 0;
        state.bx = 0;
        state.cx = record;
        writeVariable(state,"PM2_PICTUER_NUM",record);
        blitPattern(state, false, true, 0);
        if (readVariable(state, "PM2_PT_LAST_ERROR") != 0) return false;
        changed += readVariable(state, "PM2_PT_PIXEL_COUNT");
    }
    bool ok = true;
    if (frameNumber == 1) {
        clearPattern(state);
        writeVariable(state, "PM2_PIC_NUMBER", readVariable(state, "ROOM_PIC"));
        writeVariable(state, "PM2_PICTUER_NUM", 0); // even an invalid PICNUM
        if (!composeRoomPicture(state, readVariable(state, "ROOM_PIC"))) return false;
    } else {
        ok = drawRpgFrameUnit(state);
    }

    auto& page = video_.legacyWritePage();
    page.active = true;
    page.resource = frameResources.front();
    page.sourceScript = state.sourceScript;
    page.sourceLine = state.sourceLine;
    page.selectedBank = selectedPatternBank_;
    page.mode = 0;
    page.record = frameNumber == 1 ? -1 : 2;
    page.destinationXBytes = 0;
    page.destinationY = 0;
    page.fullScreen = std::all_of(page.alpha.begin(), page.alpha.end(),
                                  [](std::uint8_t value) { return value != 0U; });
    writeStringVariable(state, "PM2_PT_LAST_RESOURCE", page.resource);
    if (frameNumber == 1) {
        writeVariable(state, "PM2_PT_ACTIVE", 1);
        writeVariable(state, "PM2_PT_RECORD", -1);
        writeVariable(state, "PM2_PT_X", 0);
        writeVariable(state, "PM2_PT_Y", 0);
        writeVariable(state, "PM2_PT_WIDTH", 640);
        writeVariable(state, "PM2_PT_HEIGHT", 400);
        writeVariable(state, "PM2_PT_PIXEL_COUNT", changed);
    }
    return ok;
}

bool Pc98ScriptSession::composeRoomPicture(PmBasicAbiState& state,
                                           std::int32_t picture, bool overlap) {
    // PICTUR_01N uses C1PATEFC(1/0); PT_FRMFULL uses normal PUT.
    // A suspended PIC(1) must not reload or clear its bank on retry.
    if (picture < 0 || picture >= 6) return true;
    const auto resource = "P00" + std::to_string(picture + 1) + ".PT1";
    const bool pending = overlap && readVariable(state, "PM2_PT_OVERLAP_PENDING") != 0;
    if (!pending) {
        auto loadState = state;
        if (!loadGeneratedPattern(loadState, resource, false)) return false;
        writeVariable(state, "PM2_PICTUER_NUM", 0);
    }
    auto transfer = state;
    transfer.ax = 46;
    transfer.bx = 34;
    transfer.cx = 0;
    // BBOVLP is separate from PM-BASIC MY_PUT_MODE.
    const auto savedMode = ptmdOverlapMode_;
    if (overlap) ptmdOverlapMode_ = 1;
    try {
        blitPattern(transfer, false, false, 0, -1, -1, -1, -1, overlap);
    } catch (...) {
        ptmdOverlapMode_ = savedMode;
        throw;
    }
    ptmdOverlapMode_ = savedMode;
    if (transfer.yield) {
        state.yield = true;
        state.repeatOnYield = true;
        state.yieldReason = "PIC(1) pattern overlap pacing";
    } else if (hostWaitResumeNative_ == "PIC") {
        hostWaitResumeNative_.clear();
    }
    auto& target = patternDrawTarget_ == 3 ? girlBedBackground_ : patternDrawTarget_ ? virtualBackground_ : video_.legacyWritePage();
    target.destinationXBytes = 0;
    target.destinationY = 0;
    target.resource = resource;
    target.sourceScript = state.sourceScript;
    target.sourceLine = state.sourceLine;
    writeVariable(state, "PM2_PIC_NUMBER", picture);
    writeVariable(state, "PM2_PIC_ROOM_ACTIVE", target.active ? 1 : 0);
    writeVariable(state, "PM2_PIC_ROOM_PIXEL_COUNT", readVariable(state, "PM2_PT_PIXEL_COUNT"));
    writeStringVariable(state, "PM2_PIC_ROOM_RESOURCE", resource);
    return readVariable(state, "PM2_PT_LAST_ERROR") == 0;
}

bool Pc98ScriptSession::composeProfile(PmBasicAbiState& state,
                                       std::int32_t operation) {
    if (operation >= 5 && operation <= 8) {
        const auto savedDisplayPage = video_.displayPage();
        const auto savedWritePage = video_.writePage();
        // WIDPROF_R_* calls only the narrow RPG HUD painters. They do not
        // install FXPROF or clear the current PC-98 page.
        if (operation != 8 || readVariable(state, "EQUIP_ICON") == 0 ||
            readVariable(state, "ARMS_ICON") == 0) {
            if (!findPatternBank(15) && !ensureRpgCalendarBank(state)) return false;
        }
        if (operation != 8) {
            patternDrawTarget_ = 0;
            writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
            if (operation == 5) writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
        }
        std::size_t paintedParts = 0;
        auto paint = [&](std::int32_t bank, std::int32_t record,
                         std::int32_t x, std::int32_t y) {
            selectedPatternBank_ = bank;
            state.ax = x;
            state.bx = y;
            state.cx = record;
            // ICON_PUT uses its own NUM1 and passes CX directly; only
            // PICTUER's number/cover path changes the shared NUM.
            if (bank == 15) {
                patternDrawTarget_ = 0;
                writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
                writeVariable(state,"PM2_PICTUER_NUM",record);
            }
            writeVariable(state, "PM2_PTBK_BANK", bank);
            blitPattern(state, false, false, 0);
            if (readVariable(state, "PM2_PT_LAST_ERROR") != 0) return false;
            ++paintedParts;
            return true;
        };
        auto paintDigits = [&](std::int32_t value, int count,
                               int recordBase, int x, int y,
                               int graphBytesPerDigit) {
            // DECSTR consumes an unsigned WORD for the mid-size HP/MP field.
            if (recordBase == 50) value = static_cast<std::uint16_t>(value);
            // PUT_NUMBER clears the entire seven-byte field, even leading blanks.
            if (recordBase == 30) {
                auto& page = video_.legacyWritePage();
                for (int row = 0; row < 16; ++row)
                    for (int col = 0; col < count * 8; ++col) {
                        const auto at = static_cast<std::size_t>(y + row) * 640U + x*8 + col;
                        page.indexedPixels[at] = 0; page.alpha[at] = 255;
                    }
            }
            std::string digits = std::to_string(value);
            if (digits.size() > static_cast<std::size_t>(count))
                digits.erase(0, digits.size() - static_cast<std::size_t>(count));
            const int offset = count - static_cast<int>(digits.size());
            for (int i = 0; i < count; ++i) {
                const int destinationX = x + i * graphBytesPerDigit;
                if (i < offset) {
                    if (recordBase == 30) {
                        // PUT_NUMBER skips leading spaces; only PUT_MIDNUM
                        // clears those cells through BOXPAL.
                        continue;
                    }
                    // PUT_MIDNUM erases leading blank cells through BOXPAL.
                    // On the RPG page those cells use the background palette
                    // zero; retain the source-owned rectangle exactly.
                    const int width = (graphBytesPerDigit + 1) * 8; // inclusive VX2=XX1+2
                    for (int row = 0; row < 16; ++row) {
                        const int py = y + row;
                        if (py < 0 || py >= 400) continue;
                        for (int col = 0; col < width; ++col) {
                            const int px = destinationX * 8 + col;
                            if (px < 0 || px >= 640) continue;
                            const auto at = static_cast<std::size_t>(py) * 640U +
                                            static_cast<std::size_t>(px);
                            video_.legacyWritePage().indexedPixels[at] = 0;
                            video_.legacyWritePage().alpha[at] = 255;
                        }
                    }
                    continue;
                }
                const char ch = digits[static_cast<std::size_t>(i - offset)];
                if (ch == '-') {
                    auto& page = video_.legacyWritePage();
                    for (int row = y+6; row < y+8; ++row)
                        for (int col = 0; col < 7; ++col) {
                            const auto at = static_cast<std::size_t>(row)*640U + destinationX*8 + col;
                            page.indexedPixels[at] = 3; page.alpha[at] = 255;
                        }
                } else if (!paint(15, recordBase + ch - '0', destinationX, y)) return false;
            }
            return true;
        };

        const auto drawHud = [&]() -> bool {
        switch (operation) {
        case 5: // WIDPROF_R_GOLD -> PT_RPGPROF_GOLD -> PUT_NUMBER.
            if (!paintDigits(readVariable(state, "GOLD_GIRL"), 7, 30,
                             70, 107, 1)) return false;
            break;
        case 6: // WIDPROF_R_HP -> PARA_UP_CUT -> PT_RPGPROF_HP.
            if (!paintDigits(std::min(pc98SignedWordProjection(static_cast<std::uint16_t>(readVariable(state, "W_HP"))), 999), 3, 50,
                             65, 87, 2)) return false;
            break;
        case 7: // WIDPROF_R_MP -> PARA_UP_CUT -> PT_RPGPROF_MP.
            if (!paintDigits(std::min(pc98SignedWordProjection(static_cast<std::uint16_t>(readVariable(state, "W_MP"))), 999), 3, 50,
                             73, 87, 2)) return false;
            break;
        case 8: { // WIDPROF_R_ARMS -> PT_RPGPROF_ARMS_ICON.
            const auto equip = readVariable(state, "EQUIP_ICON");
            const auto arms = readVariable(state, "ARMS_ICON");
            const std::array<std::int32_t, 2> iconIds{equip, arms};
            for (std::size_t i = 0; i < iconIds.size(); ++i) {
                const auto x = static_cast<std::int32_t>(68 + i * 4U);
                if (iconIds[i] == 0) {
                    if (!paint(15, 40, x, 136)) return false;
                } else if (iconIds[i] >= 88 && iconIds[i] <= 97) {
                    selectedPatternBank_ = 100;
                    auto& iconBank = selectedPatternBank();
                    if (iconBank.records.empty() ||
                        iconBank.resources.empty() ||
                        iconBank.resources.front() != "ICON88.INC") {
                        const auto bytes = pc98Icon88Pt1Bytes();
                        auto decoded = ClassicPt1Decoder::decode(
                            std::vector<std::uint8_t>(bytes.begin(), bytes.end()),
                            "ICON88.INC");
                        if (decoded.parts.size() != 10U) {
                            setPatternOperationError(
                                state, "embedded ICON88 source bank is not ten records");
                            return false;
                        }
                        iconBank.files.clear();
                        iconBank.resources.clear();
                        iconBank.records.clear();
                        iconBank.generation =
                            iconBank.generation ==
                                    std::numeric_limits<std::uint64_t>::max()
                                ? 1U
                                : iconBank.generation + 1U;
                        iconBank.files.push_back(std::move(decoded));
                        iconBank.resources.emplace_back("ICON88.INC");
                        for (std::size_t record = 0; record < 10U; ++record)
                            iconBank.records.push_back(PatternRecord{0U, record});
                    }
                    if (!paint(100, iconIds[i] - 88, x, 136)) return false;
                } else {
                    if (iconIds[i] < 1 || iconIds[i] > 106) {
                        setPatternOperationError(
                            state, "RPG icon id is outside the source ICON.PT1 range");
                        return false;
                    }
                    selectedPatternBank_ = 102;
                    if (selectedPatternBank().resources.empty() ||
                        selectedPatternBank().resources.front() != "ICON.PT1") {
                        if (!loadGeneratedPattern(state, "ICON.PT1", false))
                            return false;
                    }
                    const auto record = iconIds[i] >= 98
                                            ? iconIds[i] - 11
                                            : iconIds[i] - 1;
                    if (!paint(102, record, x, 136)) return false;
                }
            }
            break;
        }
        }
        return true;
        };
        const auto otherWritePage = savedWritePage == HardwarePage::Page0
                                        ? HardwarePage::Page1 : HardwarePage::Page0;
        const bool firstOk = drawHud();
        video_.selectPages(savedDisplayPage, otherWritePage);
        const bool secondOk = drawHud();
        video_.selectPages(savedDisplayPage, savedWritePage);
        if (!firstOk || !secondOk) return false;
        video_.legacyWritePage().active = true;
        video_.legacyWritePage().sourceScript = state.sourceScript;
        video_.legacyWritePage().sourceLine = state.sourceLine;
        video_.legacyWritePage().selectedBank = selectedPatternBank_;
        video_.legacyWritePage().mode = 0;
        video_.legacyWritePage().record = -1;
        video_.legacyWritePage().destinationXBytes = 0;
        video_.legacyWritePage().destinationY = 0;
        video_.legacyWritePage().width = 640;
        video_.legacyWritePage().height = 400;
        video_.legacyWritePage().fullScreen = std::all_of(
            video_.legacyWritePage().alpha.begin(), video_.legacyWritePage().alpha.end(),
            [](std::uint8_t value) { return value != 0U; });
        writeVariable(state, "PM2_PROFILE_MODE", operation);
        writeVariable(state, "PM2_PROFILE_ACTIVE", 1);
        writeVariable(state, "PM2_PROFILE_PIXEL_COUNT",
                      static_cast<std::int32_t>(paintedParts));
        writeStringVariable(state, "PM2_PROFILE_LAST_RESOURCE",
                            operation == 8 ? "ICON.PT1" :
                            operation == 5 ? "FXNUM.PT1" : "FXMIDN.PT1");
        return true;
    }
    if (operation == 2) {
        // WIDPROF_SHOW calls ALL_SHOW without reinstalling FXPROF. Every
        // PT_PROFILE_* child writes the current source VRAM page here.
        std::int32_t paintedParts = 0;
        if (!paintSourceProfileFields(state, paintedParts)) return false;
        writeVariable(state, "PM2_PROFILE_MODE", operation);
        writeVariable(state, "PM2_PROFILE_ACTIVE", 1);
        writeVariable(state, "PM2_PROFILE_PIXEL_COUNT", paintedParts);
        writeStringVariable(state, "PM2_PROFILE_LAST_RESOURCE", "FXPROF.PT1");
        return true;
    }
    if (operation == 3 || operation == 4) {
        if (!findPatternBank(15) && !ensureRpgCalendarBank(state)) return false;
        selectedPatternBank_ = 15;
        patternDrawTarget_ = 0;
        writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
        if (operation == 3) writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
        writeVariable(state, "PM2_PTBK_BANK", 15);
        std::int32_t drawn = 0;
        auto drawRecord = [&](int record, int x, int y) {
            state.ax = x;
            state.bx = y;
            state.cx = record;
            writeVariable(state,"PM2_PICTUER_NUM",record);
            blitPattern(state, false, false, 0);
            if (readVariable(state, "PM2_PT_LAST_ERROR") != 0) return false;
            ++drawn;
            return true;
        };
        if (operation == 3) {
            // PT_PROFILE_GOLD -> PUT_NUMBER, seven FXNUM cells at (70,70).
            const auto value = readVariable(state, "GOLD_GIRL");
            // PUT_NUMBER performs BOXPAL(0) across all seven cells before it
            // writes significant FXNUM records; shorter values must erase the
            // previous leading digits from the current VRAM page.
            auto& page = video_.legacyWritePage();
            for (int y = 70; y < 86; ++y) {
                for (int x = 70 * 8; x < 77 * 8; ++x) {
                    const auto at = static_cast<std::size_t>(y) * 640U +
                                    static_cast<std::size_t>(x);
                    page.indexedPixels[at] = 0U;
                    page.alpha[at] = 255U;
                }
            }
            auto digits = std::to_string(value);
            if (digits.size() > 7U) digits.erase(0, digits.size() - 7U);
            const auto first = 7 - static_cast<int>(digits.size());
            for (int i = first; i < 7; ++i) {
                const char ch = digits[static_cast<std::size_t>(i - first)];
                if (ch == '-') {
                    for (int y = 76; y < 78; ++y)
                        for (int x = (70 + i) * 8; x < (70 + i) * 8 + 7; ++x) {
                            const auto at = static_cast<std::size_t>(y) * 640U + x;
                            page.indexedPixels[at] = 3; page.alpha[at] = 255;
                        }
                    ++drawn;
                } else if (!drawRecord(30 + ch - '0', 70 + i, 70)) return false;
            }
        } else {
            // PT_PROFILE_AGE emits tens then ones through PT_S_MID_NUMBER.
            const auto age = readVariable(state, "P_NENREI");
            if (age < 0 || age > 99) {
                setPatternOperationError(state,
                                         "profile age is outside the two source digit cells");
                return false;
            }
            if (!drawRecord(50 + age / 10, 61, 64) ||
                !drawRecord(50 + age % 10, 63, 64)) return false;
        }
        video_.legacyWritePage().active = true;
        video_.legacyWritePage().sourceScript = state.sourceScript;
        video_.legacyWritePage().sourceLine = state.sourceLine;
        video_.legacyWritePage().selectedBank = selectedPatternBank_;
        video_.legacyWritePage().mode = 0;
        video_.legacyWritePage().record = -1;
        video_.legacyWritePage().destinationXBytes = 0;
        video_.legacyWritePage().destinationY = 0;
        video_.legacyWritePage().width = 640;
        video_.legacyWritePage().height = 400;
        video_.legacyWritePage().fullScreen = std::all_of(
            video_.legacyWritePage().alpha.begin(), video_.legacyWritePage().alpha.end(),
            [](std::uint8_t value) { return value != 0U; });
        writeVariable(state, "PM2_PROFILE_MODE", operation);
        writeVariable(state, "PM2_PROFILE_ACTIVE", 1);
        writeVariable(state, "PM2_PROFILE_PIXEL_COUNT", drawn);
        writeStringVariable(state, "PM2_PROFILE_LAST_RESOURCE", "FXPROF.PT1");
        return true;
    }
    if (operation != 1) return false; // outside the eight documented entries
    std::size_t changed = 0;
    // PT_PROFILE_LD clears/loads bank 3, then PT_PROFILE_FRM selects it.
    selectedPatternBank_ = 3;
    patternDrawTarget_ = 0;
    writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
    writeVariable(state, "PM2_PTBK_BANK", 3);
    if (!loadGeneratedPattern(state, "FXPROF.PT1", false)) return false;
    state.ax = Pc98MainRoomLayout::profileFrame.xBytes;
    state.bx = Pc98MainRoomLayout::profileFrame.yScanline;
    state.cx = 0;
    writeVariable(state, "PM2_PICTUER_NUM", 0);
    blitPattern(state, false, false, 0);
    if (readVariable(state, "PM2_PT_LAST_ERROR") != 0) return false;
    ++changed;
    if (operation == 1) {
        // WIDPROF_SET -> PT_PROFILE_LD -> PT_PROFILE_FRM -> ALL_SHOW.
        // The frame and unit precede every live profile field on the same
        // selected VRAM page, matching the original call tree.
        if (!drawRpgFrameUnit(state, 70)) return false;
        std::int32_t paintedParts = 0;
        if (!paintSourceProfileFields(state, paintedParts)) return false;
        changed += static_cast<std::size_t>(paintedParts);
    }
    video_.legacyWritePage().active = true;
    video_.legacyWritePage().sourceScript = state.sourceScript;
    video_.legacyWritePage().sourceLine = state.sourceLine;
    video_.legacyWritePage().selectedBank = selectedPatternBank_;
    video_.legacyWritePage().mode = 0;
    video_.legacyWritePage().record = -1;
    video_.legacyWritePage().destinationXBytes = 0;
    video_.legacyWritePage().destinationY = 0;
    video_.legacyWritePage().width = 640;
    video_.legacyWritePage().height = 400;
    video_.legacyWritePage().fullScreen = std::all_of(
        video_.legacyWritePage().alpha.begin(), video_.legacyWritePage().alpha.end(),
        [](std::uint8_t value) { return value != 0U; });
    writeVariable(state, "PM2_PROFILE_MODE", operation);
    writeVariable(state, "PM2_PROFILE_ACTIVE", 1);
    writeVariable(state, "PM2_PROFILE_PIXEL_COUNT", static_cast<std::int32_t>(changed));
    writeStringVariable(state, "PM2_PROFILE_LAST_RESOURCE", "FXPROF.PT1");
    return true;
}

bool Pc98ScriptSession::composeGirl(PmBasicAbiState& state,
                                    std::int32_t operation,
                                    std::int32_t directAge,
                                    std::int32_t directBody,
                                    std::int32_t directFace,
                                    std::int32_t directBreast,
                                    std::int32_t directDress,
                                    std::int32_t directDamage,
                                    std::uint8_t pictureSelector) {
    const auto commitGirlPixels = [this, &state](
                                      const std::vector<std::uint8_t>& pixels,
                                      const std::vector<std::uint8_t>& coverage,
                                      std::string_view resource) {
        constexpr std::size_t pageWidth = 640U;
        constexpr std::size_t pageHeight = 400U;
        constexpr std::size_t pagePixels = pageWidth * pageHeight;
        if (pixels.size() != pagePixels || coverage.size() != pagePixels) {
            setPatternError(state, 120,
                            "WIDGIRL source page write has invalid surface geometry");
            return false;
        }
        auto& target = video_.legacyWritePage();
        if (target.width != static_cast<int>(pageWidth) ||
            target.height != static_cast<int>(pageHeight) ||
            target.indexedPixels.size() != pagePixels ||
            target.alpha.size() != pagePixels) {
            setPatternError(state, 120,
                            "WIDGIRL selected VRAM page is not 640x400");
            return false;
        }
        for (std::size_t index = 0; index < pagePixels; ++index) {
            if (coverage[index] == 0U) continue;
            target.indexedPixels[index] =
                static_cast<std::uint8_t>(pixels[index] & 0x0fU);
            target.alpha[index] = 255U;
        }
        target.active = true;
        target.resource = std::string(resource);
        target.sourceScript = state.sourceScript;
        target.sourceLine = state.sourceLine;
        return true;
    };

    constexpr int pageWidth = 640;
    constexpr int pageHeight = 400;
    struct GirlCopy {
        Pc98Ara ara;
        int xBytes;
        int y;
        int widthBytes;
        int height;
    };
    const auto actorCopy = [](int damage) {
        return damage == 0 ? GirlCopy{Pc98Ara::Ara001, 20, 0, 38, 400}
                           : GirlCopy{Pc98Ara::Ara003, 20, 200, 60, 200};
    };
    const auto tagWritePage = [this, &state](std::string_view resource) {
        auto& page = video_.legacyWritePage();
        page.active = true;
        page.resource = resource;
        page.destinationXBytes = 0;
        page.destinationY = 0;
        page.sourceScript = state.sourceScript;
        page.sourceLine = state.sourceLine;
    };
    const auto stageCopy = [this](const GirlCopy& copy,
                                         const std::vector<std::uint8_t>& pixels) {
        const int width = copy.widthBytes * 8;
        std::vector<std::uint8_t> scratch(static_cast<std::size_t>(width) * copy.height);
        for (int y = 0; y < copy.height; ++y) {
            const auto row = static_cast<std::size_t>(copy.y + y) * pageWidth;
            std::copy_n(pixels.begin() + row + copy.xBytes * 8, width,
                        scratch.begin() + static_cast<std::size_t>(y) * width);
        }
        auto ara = indexedAraSurface(video_, copy.ara);
        ara.putOpaque(scratch, width, copy.height, Pc98ByteX{0}, 0);
    };
    const auto transferCopy = [this, &state, &tagWritePage](
                                  const GirlCopy& copy, std::string_view resource,
                                  int overlapFrame, bool clearGirl) {
        writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
        auto& page = video_.legacyWritePage();
        if (page.width != pageWidth || page.height != pageHeight ||
            page.indexedPixels.size() != pageWidth * pageHeight ||
            page.alpha.size() != page.indexedPixels.size()) {
            setPatternError(state, 120, "WIDGIRL selected VRAM page is not 640x400");
            return false;
        }
        const int x = copy.xBytes * 8;
        const int width = copy.widthBytes * 8;
        const auto ara = indexedAraSurface(video_, copy.ara);
        const auto& pixels = ara.pixels();
        if (overlapFrame < 0) {
            for (int y = 0; y < copy.height; ++y) {
                const auto dest = static_cast<std::size_t>(copy.y + y) * pageWidth + x;
                std::copy_n(pixels.begin() + static_cast<std::size_t>(y) * ara.width(),
                            width, page.indexedPixels.begin() + dest);
                std::fill_n(page.alpha.begin() + dest, width, 255U);
                if (clearGirl) std::fill_n(girl_.alpha.begin() + dest, width, 0U);
            }
        } else {
            std::vector<std::uint8_t> scratch(static_cast<std::size_t>(width) * copy.height);
            for (int y = 0; y < copy.height; ++y) {
                std::copy_n(pixels.begin() + static_cast<std::size_t>(y) * ara.width(),
                            width, scratch.begin() + static_cast<std::size_t>(y) * width);
            }
            applyPc98OverlapFrame(scratch, width, copy.widthBytes, copy.height,
                                 page.indexedPixels, page.alpha, pageWidth,
                                 x, copy.y, overlapFrame,
                                 clearGirl ? &girl_.indexedPixels : nullptr,
                                 clearGirl ? &girl_.alpha : nullptr);
        }
        tagWritePage(resource);
        return true;
    };
    const auto sceneryResource = [](int picture) -> std::string {
        return picture >= 0 && picture < 6
            ? "P00" + std::to_string(picture + 1) + ".PT1" : std::string{};
    };
    const auto loadGirlBank = [this, &state](int bank, const std::string& first,
                                            const std::string& second = {}) {
        selectedPatternBank_ = bank;
        writeVariable(state, "PM2_PTBK_BANK", bank);
        clearPattern(state);
        return (first.empty() || loadGeneratedPattern(state, first, true)) &&
               (second.empty() || loadGeneratedPattern(state, second, true));
    };
    const auto assignGirlPatternTarget = [this, &state](int target) {
        patternDrawTarget_ = target;
        writeVariable(state, "PM2_PIC_DRAW_TARGET", target);
    };
    const auto continueOverlap = [this, &state, &transferCopy, &actorCopy](
                                     int damage, int nextFrame) {
        const auto copy = actorCopy(damage);
        const auto resource = damage == 0 ? "WIDGIRL/PT_GIRL_FULL"
                                          : "WIDGIRL/PT_GIRL_DAMEG";
        while (nextFrame < 16) {
            if (interactive_ && readVariable(state, "PM2_TIMER1_REMAINING") > 0) {
                state.yield = true;
                state.repeatOnYield = true;
                state.yieldReason = "WIDGIRL OVLAP frame pacing";
                return true;
            }
            if (hostWaitResumeNative_ == "PIC" || hostWaitResumeNative_ == "WWGIRL")
                hostWaitResumeNative_.clear();
            if (!transferCopy(copy, resource, nextFrame, false)) return false;
            writeVariable(state, "PM2_WWGIRL_DRAW_FRAMES", ++nextFrame);
            writeVariable(state, "PM2_TIMER1_REMAINING", 6);
            writeVariable(state, "PM2_TIMER1_ACTIVE", 1);
        }
        writeVariable(state, "PM2_WWGIRL_DRAW_PENDING", 0);
        return true;
    };
    if (readVariable(state, "PM2_WWGIRL_DRAW_PENDING") != 0) {
        const auto nextFrame = readVariable(state, "PM2_WWGIRL_DRAW_FRAMES");
        if (readVariable(state, "PM2_WWGIRL_DRAW_OPERATION") != operation ||
            readVariable(state, "PM2_WWGIRL_DRAW_PIC") != pictureSelector ||
            nextFrame < 1 || nextFrame >= 16) {
            setPatternError(state, 120, "WIDGIRL invalid saved OVLAP call");
            return false;
        }
        return continueOverlap(girl_.damage, nextFrame);
    }

    if (operation == 7) {
        constexpr int kFadeSteps = 20;
        constexpr int kWaitTicks = 2;
        const auto pending =
            readVariable(state, "PM2_WWGIRL_SMOOTH_PENDING") != 0;
        const auto publishEffect = [this, &state]() {
            writeVariable(state, "PM2_EFFECT_LAST", effect_.operation);
            writeVariable(state, "PM2_EFFECT_ACTIVE", effect_.active ? 1 : 0);
            writeVariable(state, "PM2_EFFECT_KIND", effect_.kind);
            writeVariable(state, "PM2_EFFECT_LEVEL", effect_.level);
            writeVariable(state, "PM2_EFFECT_COLOR", effect_.color);
            writeStringVariable(state, "PM2_EFFECT_SOURCE_SCRIPT",
                                effect_.sourceScript);
            writeVariable(state, "PM2_EFFECT_SOURCE_LINE",
                          static_cast<std::int32_t>(effect_.sourceLine));
        };
        const auto prepareFade = [this, &state](bool fadeIn, int step) {
            writeVariable(state, "CRXVEW", 0);
            writeVariable(state, "CRXCNS", 100);
            writeVariable(state, "CRXBRI", (fadeIn ? step : 20 - step) * 5);
            writeVariable(state, "CRXWHI", 0);
        };
        const auto commitFade = [this, &state, &publishEffect](bool fadeIn, int step) {
            const auto& source = palette_.tables[0];
            commitSourcePalettePhase(fadeIn ? Pc98EfcSelector::FadeIn
                                            : Pc98EfcSelector::FadeOut,
                                     step, source.sourceHsb);
            const int level = (fadeIn ? 20 - step : step) * 255 / 20;
            effect_.active = level > 0;
            effect_.operation = static_cast<int>(
                fadeIn ? Pc98EfcSelector::FadeIn : Pc98EfcSelector::FadeOut);
            effect_.kind = level > 0 ? kPc98PaletteRegisterEffectKind : 0;
            effect_.level = level;
            effect_.color = 0;
            effect_.sourceScript = state.sourceScript;
            effect_.sourceLine = state.sourceLine;
            publishEffect();
        };
        const auto scheduleWait = [this, &state]() {
            writeVariable(state, "PM2_TIMER1_REMAINING", 2);
            writeVariable(state, "PM2_TIMER1_ACTIVE", 1);
            state.yield = true;
            state.repeatOnYield = true;
            state.yieldReason = "WWGIRL smooth fade pacing";
        };
        const auto stageSmooth = [this, &state, pictureSelector, &loadGirlBank,
                                  &sceneryResource, &assignGirlPatternTarget]() {
            if (!composeGirl(state, 3, -1, -1, -1, -1, -1, -1,
                             pictureSelector)) return false;
            assignGirlPatternTarget(0); // GIRL_DAMEG_CLR / GIRL_NORMAL_CLR
            if (girl_.damage != 0)
                writeVariable(state, "PM2_PIC_NUMBER", readVariable(state, "ROOM_PIC"));
            return girl_.damage == 0
                ? loadGirlBank(0, "FRMMAINR.PT1")
                : loadGirlBank(5, sceneryResource(readVariable(state, "ROOM_PIC")));
        };
        const auto drawTarget = [this, &state, &actorCopy, &transferCopy,
                                 &commitGirlPixels]() {
            // Both recovery paths use records loaded before FEDOUT.
            auto drawWall = [this, &state, &commitGirlPixels](
                                int bankNumber, int top, int left, int offsetX,
                                int offsetY, std::string_view resource) {
                const auto* bank = findPatternBank(bankNumber);
                if (!bank || bank->records.empty()) return true;
                const auto& image = bank->files.at(bank->records.front().fileIndex).image;
                std::vector<std::uint8_t> pixels(640U * 400U, 0U);
                std::vector<std::uint8_t> alpha(pixels.size(), 0U);
                for (int y = top; y < 400 && y - offsetY < static_cast<int>(image.height); ++y) {
                    for (int x = left; x < 640 && x - offsetX < static_cast<int>(image.width); ++x) {
                        const auto from = static_cast<std::size_t>(y - offsetY) *
                                              image.width + (x - offsetX);
                        const auto to = static_cast<std::size_t>(y) * 640 + x;
                        pixels[to] = image.pixels[from];
                        alpha[to] = image.alpha[from];
                    }
                }
                return commitGirlPixels(pixels, alpha, resource);
            };
            if (girl_.damage == 0) {
                writeVariable(state,"PM2_PICTUER_NUM",0);
                if (!drawWall(0, 200, 464, 0, 0, "GIRL_DAMEG_CLR")) return false;
            } else {
                writeVariable(state,"PM2_PICTUER_NUM",0);
                if (!drawWall(0, 0, 160, 0, 0, "GIRL_NORMAL_CLR") ||
                    !drawWall(5, 34, 46 * 8, 46 * 8, 34, "GIRL_NORMAL_CLR"))
                    return false;
            }
            if (!transferCopy(actorCopy(girl_.damage),
                              girl_.damage == 0 ? "WIDGIRL/PT_GIRL_FULL"
                                                : "WIDGIRL/PT_GIRL_DAMEG",
                              -1, false)) return false;
            girl_.operation = 7;
            writeVariable(state, "PM2_WWGIRL_OPERATION", 7);
            return true;
        };

        if (!pending) {
            writeVariable(state, "PM2_WWGIRL_SMOOTH_PENDING", 1);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_PHASE", 1);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_PROGRESS", 0);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_MODE", 1);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_OLD_DAMAGE",
                          girl_.active ? girl_.damage
                                       : std::clamp(readVariable(state, "GIRL_DAMEG"), 0, 1));
            writeVariable(state, "PM2_WWGIRL_SMOOTH_FADEOUT_WAITS", 0);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_FADEIN_WAITS", 0);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_WAIT_TICKS", 0);
            if (!stageSmooth()) {
                writeVariable(state, "PM2_WWGIRL_SMOOTH_MODE", 0);
                writeVariable(state, "PM2_WWGIRL_SMOOTH_PENDING", 0);
                return false;
            }
            writeVariable(state, "PM2_WWGIRL_SMOOTH_STAGED", 1);
            stopInterruptEfcPaletteTransition();
            stopMushaPaletteTransition();
            prepareFade(false, 0);
            if (!interactive_) {
                // PLTEFC.ASM FEDOUT/FEDIN each execute 20 COLOR_STEP=5
                // waits plus one terminal DSPWAIT, with WAIT_TIMER=2.
                writeVariable(state, "PM2_WWGIRL_SMOOTH_FADEOUT_WAITS",
                              kFadeSteps + 1);
                writeVariable(state, "PM2_WWGIRL_SMOOTH_FADEIN_WAITS",
                              kFadeSteps + 1);
                writeVariable(state, "PM2_WWGIRL_SMOOTH_WAIT_TICKS",
                              2 * (kFadeSteps + 1) * kWaitTicks);
                commitFade(false, kFadeSteps);
                writeVariable(state, "PM2_PC98_MESSAGE_MODE", 1);
                if (!drawTarget()) return false;
                commitFade(true, kFadeSteps);
                writeVariable(state, "PM2_PC98_MESSAGE_MODE", 0);
                writeVariable(state, "PM2_WWGIRL_SMOOTH_STAGED", 0);
                writeVariable(state, "PM2_WWGIRL_SMOOTH_MODE", 0);
                writeVariable(state, "PM2_WWGIRL_SMOOTH_PENDING", 0);
                writeVariable(state, "PM2_WWGIRL_SMOOTH_PHASE", 0);
                writeVariable(state, "PM2_WWGIRL_SMOOTH_PROGRESS", 0);
                writeVariable(state, "PM2_TIMER1_REMAINING", 0);
                return true;
            }
            writeVariable(state, "PM2_WWGIRL_SMOOTH_FADEOUT_WAITS", 1);
            scheduleWait();
            return true;
        }

        // A repeated native entry is not itself a V-SYNC interrupt.
        if (interactive_ && readVariable(state, "PM2_TIMER1_REMAINING") > 0) {
            state.yield = true;
            state.repeatOnYield = true;
            state.yieldReason = "WWGIRL smooth fade pacing";
            return true;
        }
        if (hostWaitResumeNative_ == "PIC" || hostWaitResumeNative_ == "WWGIRL")
            hostWaitResumeNative_.clear();
        const auto phase = readVariable(state, "PM2_WWGIRL_SMOOTH_PHASE");
        const auto progress = readVariable(state, "PM2_WWGIRL_SMOOTH_PROGRESS") + 1;
        writeVariable(state, "PM2_WWGIRL_SMOOTH_PROGRESS", progress);
        writeVariable(state, "PM2_WWGIRL_SMOOTH_WAIT_TICKS",
                      readVariable(state, "PM2_WWGIRL_SMOOTH_WAIT_TICKS") +
                          kWaitTicks);
        if (phase == 1) {
            writeVariable(state, "PM2_WWGIRL_SMOOTH_FADEOUT_WAITS", progress);
            commitFade(false, progress - 1);
            if (progress <= kFadeSteps) {
                prepareFade(false, progress);
                scheduleWait();
                return true;
            }
            writeVariable(state, "PM2_PC98_MESSAGE_MODE", 1);
            if (!drawTarget()) return false;
            prepareFade(true, 0);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_PHASE", 2);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_PROGRESS", 0);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_FADEIN_WAITS", 1);
            scheduleWait();
            return true;
        }
        if (phase == 2) {
            writeVariable(state, "PM2_WWGIRL_SMOOTH_FADEIN_WAITS", progress);
            commitFade(true, progress - 1);
            if (progress <= kFadeSteps) {
                prepareFade(true, progress);
                scheduleWait();
                return true;
            }
            writeVariable(state, "PM2_PC98_MESSAGE_MODE", 0);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_STAGED", 0);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_MODE", 0);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_PENDING", 0);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_PHASE", 0);
            writeVariable(state, "PM2_WWGIRL_SMOOTH_PROGRESS", 0);
            writeVariable(state, "PM2_WWGIRL_OPERATION", 7);
            writeVariable(state, "PM2_TIMER1_REMAINING", 0);
            girl_.operation = 7;
            return true;
        }
        setPatternError(state, 120, "GR11 smooth transition phase is invalid");
        return false;
    }
    if (operation == 6) {
        // PIC_NOW_GIRL_BODY_AGE starts at zero and is only written by
        // PT_GIRL_FULL. A query before the first full draw returns zero.
        state.ax = readVariable(state, "PM2_WWGIRL_SHOWN_AGE");
        writeVariable(state, "PM2_WWGIRL_OPERATION", operation);
        return true;
    }
    if (operation == 4 || operation == 5) {
        constexpr int pageWidth = 640;
        const auto isPending = readVariable(state, "PM2_WWGIRL_CLEAR_PENDING") != 0;
        const auto pendingOperation =
            readVariable(state, "PM2_WWGIRL_CLEAR_OPERATION");
        if (isPending && pendingOperation != operation) {
            setPatternError(state, 120,
                            "GR11 clear resumed under a different WWGIRL operation");
            return false;
        }
        // OVLAP_WAIT must finish before another mask or scratch read.
        if (isPending && interactive_ &&
            readVariable(state, "PM2_TIMER1_REMAINING") > 0) {
            state.yield = true;
            state.repeatOnYield = true;
            state.yieldReason = "WWGIRL clear OVLAP frame pacing";
            return true;
        }
        if (isPending && hostWaitResumeNative_ == "WWGIRL")
            hostWaitResumeNative_.clear();
        const int damage = isPending
            ? std::clamp(readVariable(state, "PM2_WWGIRL_CLEAR_DAMAGE"), 0, 1)
            : (static_cast<std::uint16_t>(readVariable(state, "GIRL_DAMEG")) != 0U ? 1 : 0);
        const int putMode = operation == 4 ? 1 : 0;
        const bool overlap = putMode != 0;
        writeVariable(state, "PM2_WWGIRL_PUT_MODE", putMode);
        writeVariable(state, "PM2_WWGIRL_OPERATION", operation);
        const int copyWidthBytes = damage == 0 ? 38 : 60;
        const int copyHeight = damage == 0 ? 400 : 200;
        const int destinationX = 20 * 8;
        const int destinationY = damage == 0 ? 0 : 200;
        const int sourceWidth = copyWidthBytes * 8;

        if (video_.legacyWritePage().indexedPixels.size() != pageWidth * 400U ||
            video_.legacyWritePage().alpha.size() != video_.legacyWritePage().indexedPixels.size()) {
            video_.legacyWritePage().indexedPixels.assign(pageWidth * 400U, 0U);
            video_.legacyWritePage().alpha.assign(video_.legacyWritePage().indexedPixels.size(), 0U);
        }
        if (girl_.indexedPixels.size() != pageWidth * 400U ||
            girl_.alpha.size() != girl_.indexedPixels.size()) {
            girl_.indexedPixels.assign(pageWidth * 400U, 0U);
            girl_.alpha.assign(girl_.indexedPixels.size(), 0U);
        }

        std::vector<std::uint8_t> sourcePixels(
            static_cast<std::size_t>(sourceWidth) * copyHeight, 0U);
        if (!isPending) {
            try {
                const auto middle = ClassicPt1Decoder::decode(
                    provider_.resources().read("FRMMAINM.PT1"), "FRMMAINM.PT1");
                if (middle.parts.size() != 1U || middle.parts.front().x != 20 ||
                    middle.parts.front().y != 0 || middle.parts.front().widthBytes != 38 ||
                    middle.parts.front().height != 400 || middle.image.width != 464 ||
                    middle.image.height != 400 ||
                    middle.image.pixels.size() != middle.image.alpha.size()) {
                    setPatternError(state, 120, "GR11 FRMMAINM source geometry mismatch");
                    return false;
                }
                if (damage == 0) {
                    for (int y = 0; y < copyHeight; ++y) {
                        for (int x = 0; x < sourceWidth; ++x) {
                            const auto from = static_cast<std::size_t>(y) * middle.image.width +
                                              destinationX + x;
                            const auto to = static_cast<std::size_t>(y) * sourceWidth + x;
                            sourcePixels[to] = middle.image.pixels[from] & 0x0fU;
                        }
                    }
                    const int picture = readVariable(state, "ROOM_PIC");
                    if (picture >= 0 && picture < 6) {
                        const auto name = "P00" + std::to_string(picture + 1) + ".PT1";
                        const auto room = ClassicPt1Decoder::decode(
                            provider_.resources().read(name), name);
                        if (room.image.width != 96 || room.image.height != 104 ||
                            room.image.pixels.size() != room.image.alpha.size()) {
                            setPatternError(state, 120,
                                            "GR11 room picture source geometry mismatch");
                            return false;
                        }
                        constexpr int roomX = (46 - 20) * 8;
                        constexpr int roomY = 34;
                        for (int y = 0; y < static_cast<int>(room.image.height); ++y) {
                            for (int x = 0; x < static_cast<int>(room.image.width); ++x) {
                                const auto from = static_cast<std::size_t>(y) * room.image.width + x;
                                if (room.image.alpha[from] == 0U) continue;
                                const auto to = static_cast<std::size_t>(roomY + y) * sourceWidth +
                                                roomX + x;
                                sourcePixels[to] = room.image.pixels[from] & 0x0fU;
                            }
                        }
                    }
                } else {
                    const auto right = ClassicPt1Decoder::decode(
                        provider_.resources().read("FRMMAINR.PT1"), "FRMMAINR.PT1");
                    if (right.parts.size() != 1U || right.parts.front().x != 58 ||
                        right.parts.front().y != 0 || right.parts.front().widthBytes != 22 ||
                        right.parts.front().height != 400 || right.image.width != 640 ||
                        right.image.height != 400 ||
                        right.image.pixels.size() != right.image.alpha.size()) {
                        setPatternError(state, 120,
                                        "GR11 damaged wall source geometry mismatch");
                        return false;
                    }
                    for (int y = 0; y < copyHeight; ++y) {
                        const int sourceY = 200 + y;
                        for (int x = 0; x < sourceWidth; ++x) {
                            const auto& wall = x < 38 * 8 ? middle : right;
                            const int wallX = x < 38 * 8 ? destinationX + x : 58 * 8 + x - 38 * 8;
                            const auto from = static_cast<std::size_t>(sourceY) * wall.image.width +
                                              wallX;
                            sourcePixels[static_cast<std::size_t>(y) * sourceWidth + x] =
                                wall.image.pixels[from] & 0x0fU;
                        }
                    }
                }
            } catch (const std::exception& error) {
                setPatternError(state, 120,
                                std::string("GR11 wall restore source: ") + error.what());
                return false;
            }
        } // first entry: build the wall, not the sleeping daughter.

        const auto copy = actorCopy(damage);
        const auto resource = damage == 0 ? "WIDGIRL/PT_GIRL_WALLX"
                                          : "WIDGIRL/PT_GIRL_BEDX";
        if (!isPending) {
            assignGirlPatternTarget(damage == 0 ? 1 : 3);
            if (damage == 0)
                writeVariable(state, "PM2_PIC_NUMBER", readVariable(state, "ROOM_PIC"));
            if (!loadGirlBank(0, "FRMMAINM.PT1", damage == 0
                    ? sceneryResource(readVariable(state, "ROOM_PIC"))
                    : "FRMMAINR.PT1")) return false;
            writeVariable(state,"PM2_PICTUER_NUM",1); // PT_GIRL_WALL / PT_GIRL_WALL60X
            auto ara = indexedAraSurface(video_, copy.ara);
            ara.putOpaque(sourcePixels, sourceWidth, copyHeight, Pc98ByteX{0}, 0);
        }

        if (overlap) {
            int completed = 0;
            if (!isPending) {
                writeVariable(state, "PM2_TIMER1_REMAINING", 0);
                writeVariable(state, "PM2_TIMER1_ACTIVE", 0);
                writeVariable(state, "PM2_WWGIRL_CLEAR_PENDING", 1);
                writeVariable(state, "PM2_WWGIRL_CLEAR_OPERATION", operation);
                writeVariable(state, "PM2_WWGIRL_CLEAR_DAMAGE", damage);
            } else {
                completed = readVariable(state, "PM2_WWGIRL_CLEAR_FRAMES");
                if (completed < 1 || completed >= 16) {
                    setPatternError(state, 120, "GR11 invalid saved OVLAP frame");
                    return false;
                }
            }
            for (int frame = completed; frame < 16; ++frame) {
                if (!transferCopy(copy, resource, frame, true)) return false;
                writeVariable(state, "PM2_WWGIRL_CLEAR_FRAMES", frame + 1);
                writeVariable(state, "PM2_TIMER1_REMAINING", 6);
                writeVariable(state, "PM2_TIMER1_ACTIVE", 1);
                if (interactive_ && frame + 1 < 16) {
                    state.yield = true;
                    state.repeatOnYield = true;
                    state.yieldReason = "WWGIRL clear OVLAP frame pacing";
                    return true;
                }
            }
        } else {
            if (!transferCopy(copy, resource, -1, true)) return false;
            writeVariable(state, "PM2_WWGIRL_CLEAR_FRAMES", 0);
        }
        writeVariable(state, "PM2_WWGIRL_CLEAR_PENDING", 0);

        girl_.operation = operation;
        girl_.active = std::any_of(girl_.alpha.begin(), girl_.alpha.end(),
                                   [](std::uint8_t alpha) { return alpha != 0U; });
        girl_.sourceScript = state.sourceScript;
        girl_.sourceLine = state.sourceLine;
        video_.legacyWritePage().active = true;
        video_.legacyWritePage().sourceScript = state.sourceScript;
        video_.legacyWritePage().sourceLine = state.sourceLine;
        writeVariable(state, "PM2_WWGIRL_ACTIVE", girl_.active ? 1 : 0);
        writeVariable(state, "PM2_WWGIRL_OPERATION", operation);
        writeVariable(state, "PM2_WWGIRL_PUT_MODE", putMode);
        writeVariable(state, "PM2_WWGIRL_PIXEL_COUNT", sourceWidth * copyHeight);
        return true;
    }
    if (operation == 8) {
        writeVariable(state, "PM2_WWGIRL_PUT_MODE", 0);
        // WIDGIRL.ASM GIRL_PUT_FACEONLY updates only P_NENREI/GIRL_FACE.
        // PICTUER.ASM PT_GIRL_FACEONLY saves and restores a 17-byte by
        // 176-line window at x=29 bytes; keep every other actor pixel and
        // all of the previous body/dress state intact.
        const int age = std::clamp(readVariable(state, "P_NENREI"), 10, 17);
        const int face = std::clamp(readVariable(state, "GIRL_FACE"), 1, 5);
        std::vector<std::string> candidates;
        if (face == 5) {
            candidates.push_back("GIRL" + std::to_string(age) +
                                 (age <= 14 ? "FB.PT1" : "F5.PT1"));
            candidates.push_back("GIRL" + std::to_string(age) +
                                 (age <= 14 ? "F5.PT1" : "FB.PT1"));
        } else {
            candidates.push_back("GIRL" + std::to_string(age) + "F" +
                                 std::to_string(face) + ".PT1");
        }

        constexpr int kSurfaceWidth = 640;
        constexpr int kSurfaceHeight = 400;
        constexpr int kFaceWindowX = 29 * 8;
        constexpr int kFaceWindowWidth = 17 * 8;
        constexpr int kFaceWindowHeight = 147 + 29;
        if (girl_.indexedPixels.size() !=
                static_cast<std::size_t>(kSurfaceWidth * kSurfaceHeight) ||
            girl_.alpha.size() != girl_.indexedPixels.size()) {
            girl_.indexedPixels.assign(
                static_cast<std::size_t>(kSurfaceWidth * kSurfaceHeight), 0U);
            girl_.alpha.assign(girl_.indexedPixels.size(), 0U);
        }

        std::string faceResource;
        std::size_t changed = 0;
        const auto& pagePixels = video_.legacyWritePage().indexedPixels;
        if (pagePixels.size() != kSurfaceWidth * kSurfaceHeight) {
            setPatternError(state, 120, "GR11 face-only VRAM page geometry is invalid");
            return false;
        }
        auto faceWritePixels = pagePixels;
        try {
            for (const auto& candidate : candidates) {
                Pt1File image;
                try {
                    image = ClassicPt1Decoder::decode(
                        provider_.resources().read(candidate), candidate);
                } catch (const std::exception&) {
                    continue;
                }
                if (image.image.width < static_cast<unsigned>(kFaceWindowX) ||
                    image.image.pixels.size() != image.image.alpha.size() ||
                    image.image.pixels.size() !=
                        static_cast<std::size_t>(image.image.width) * image.image.height) {
                    setPatternError(state, 120,
                                    "GR11 face-only PT1 surface geometry is invalid");
                    return false;
                }
                const int right = std::min(
                    kFaceWindowX + kFaceWindowWidth,
                    static_cast<int>(image.image.width));
                const int bottom = std::min(
                    kFaceWindowHeight, static_cast<int>(image.image.height));
                for (int y = 0; y < bottom; ++y) {
                    for (int x = kFaceWindowX; x < right; ++x) {
                        const auto source = static_cast<std::size_t>(y) *
                                                image.image.width +
                                            static_cast<std::size_t>(x);
                        const auto target = static_cast<std::size_t>(y) *
                                                kSurfaceWidth +
                                            static_cast<std::size_t>(x);
                        const auto value = image.image.pixels[source] & 0x0fU;
                        const bool keep = image.image.alpha[source] == 0U;
                        if (keep && value == 0U) continue;
                        faceWritePixels[target] = static_cast<std::uint8_t>(
                            (keep ? faceWritePixels[target] : 0U) | value);
                        girl_.indexedPixels[target] = faceWritePixels[target];
                        girl_.alpha[target] = 255U;
                        ++changed;
                    }
                }
                faceResource = candidate;
                break;
            }
        } catch (const std::exception& error) {
            setPatternError(state, 120,
                            std::string("GR11 face-only draw: ") + error.what());
            return false;
        }
        if (faceResource.empty()) {
            setPatternError(state, 120, "GR11 face-only PT1 resource is unavailable");
            return false;
        }
        const GirlCopy faceCopy{Pc98Ara::Ara001, 29, 0, 17, kFaceWindowHeight};
        assignGirlPatternTarget(1);
        if (!loadGirlBank(0, faceResource)) return false;
        writeVariable(state,"PM2_PICTUER_NUM",0); // GIRL_PUT
        stageCopy(faceCopy, faceWritePixels);
        if (!transferCopy(faceCopy, "WIDGIRL/PT_GIRL_FACEONLY", -1, false))
            return false;

        girl_.active = true;
        girl_.operation = operation;
        girl_.age = age;
        girl_.face = face;
        girl_.faceResource = faceResource;
        girl_.sourceScript = state.sourceScript;
        girl_.sourceLine = state.sourceLine;
        writeVariable(state, "PM2_WWGIRL_ACTIVE", 1);
        writeVariable(state, "PM2_WWGIRL_OPERATION", operation);
        writeVariable(state, "PM2_WWGIRL_AGE", age);
        writeVariable(state, "PM2_WWGIRL_FACE", face);
        // GIRL_PUT_FACEONLY only updates these two WD_GIRL words.
        writeVariable(state, "PM2_WD_GIRL_AGE", age);
        writeVariable(state, "PM2_WD_GIRL_FACE", face);
        writeVariable(state, "PM2_WWGIRL_PIXEL_COUNT",
                      static_cast<std::int32_t>(changed));
        writeStringVariable(state, "PM2_WWGIRL_FACE_RESOURCE", faceResource);
        return true;
    }
    if (operation < 1 || operation > 8) {
        throw Error("WWGIRL operation is outside implemented retail range 1..8");
    }

    const bool direct = operation == 1;
    const bool picture = pictureSelector >= 2 && pictureSelector <= 5;
    const bool smooth = readVariable(state, "PM2_WWGIRL_SMOOTH_PENDING") != 0;
    if (!picture && !smooth)
        writeVariable(state, "PM2_WWGIRL_PUT_MODE", operation == 3 ? 0 : 1);
    const bool overlap = !smooth && readVariable(state, "PM2_WWGIRL_PUT_MODE") == 1;
    // PIC calls PT_GIRL_* below WID_GIRL_DRAW/GIRL_CHECK: use resident
    // WD_GIRL values, not current gameplay stats and not a new CHECK_DRESS.
    // The bounds here are host resource guards for invalid source words.
    const auto resident = [&](const char* suffix, int fallback) {
        const auto key = std::string("PM2_WD_GIRL_") + suffix;
        if (runtime_.numericVariables().contains(key)) return readVariable(state, key);
        return fallback; // old checkpoint without the resident snapshot
    };
    const int age = std::clamp(picture ? resident("AGE", 10) : direct ? directAge : readVariable(state, "P_NENREI"), 10, 17);
    const int body = std::clamp(picture ? resident("BODY", 1) : direct ? directBody : readVariable(state, "GIRL_BODY"), 1, 2);
    int face = std::clamp(picture ? resident("FACE", 1) : direct ? directFace : readVariable(state, "GIRL_FACE"), 1, 5);
    int breast = std::clamp(picture ? resident("BREAST", 0) : direct ? directBreast : readVariable(state, "GIRL_BREAST"), 0, 1);
    int dress = std::clamp(picture ? resident("DRESS", 0) : direct ? directDress : readVariable(state, "DRESS_NUM[0]"), 0, 11);
    const int damage = picture ? (pictureSelector == 2 || pictureSelector == 4 ? 1 : 0)
        : std::clamp(direct ? directDamage : readVariable(state, "GIRL_DAMEG"), 0, 1);

    int dressBody = picture ? std::clamp(resident("DRESS_BODY", 0), 1, 2) : body;
    int dressBreast = picture ? std::clamp(resident("DRESS_BREAST", 0), 0, 1) : breast;
    if (!picture) {
        // WIDGIRL.ASM CHECK_BODY runs before CHECK_DRESS and PT_GIRL_FULL.
        if (age <= 10 && face == 5) face = 1;
        if (age <= 14) {
            breast = 0;
            dressBreast = 0;
        }
        if (dress == 0 || dress > 11) dress = 1;
        switch (dress) {
        case 1:
            dressBody = 1;
            break;
        case 2:
            if (age <= 12) dressBody = 1;
            break;
        case 3:
            dressBody = 1;
            dressBreast = 0;
            break;
        case 4:
            dressBreast = 0;
            break;
        case 5:
            dressBody = 1;
            if (age <= 12) dress = 0;
            break;
        case 6:
            dressBody = 1;
            if (age <= 13) dress = 0;
            break;
        case 7:
            dressBody = 1;
            if (age <= 12) dress = 0;
            break;
        case 8:
            dressBreast = 0;
            if (age <= 14) dress = 0;
            break;
        case 9:
            dressBody = 1;
            dressBreast = 0;
            break;
        case 10:
            dressBody = 1;
            dressBreast = 0;
            if (age <= 13) dress = 0;
            break;
        case 11:
            dressBody = 1;
            if (age <= 14) dress = 0;
            break;
        default:
            setPatternError(state, 120, "GR10 normalized dress is outside source table");
            return false;
        }
    }

    if (!picture) {
        // WIDGIRL.ASM WID_GIRL_DIRECT/GIRL_CHECK populate these resident
        // words before choosing normal/bed output. They survive PIC calls.
        writeVariable(state, "PM2_WD_GIRL_AGE", age);
        writeVariable(state, "PM2_WD_GIRL_BODY", body);
        writeVariable(state, "PM2_WD_GIRL_FACE", face);
        writeVariable(state, "PM2_WD_GIRL_BREAST", breast);
        writeVariable(state, "PM2_WD_GIRL_DRESS", dress);
        writeVariable(state, "PM2_WD_GIRL_DRESS_BODY", dressBody);
        writeVariable(state, "PM2_WD_GIRL_DRESS_BREAST", dressBreast);
        writeVariable(state, "PM2_WD_GIRL_DAMEG", damage);
    }

    // An attempted source composite is unpublished until every ASM-required
    // body/breast/face/dress mask operation has succeeded. A failed PT1 must
    // never leave a partial actor presented as a completed girl layer.
    girl_.active = false;
    writeVariable(state, "PM2_WWGIRL_ACTIVE", 0);
    if (girl_.indexedPixels.size() != 640U * 400U ||
        girl_.alpha.size() != girl_.indexedPixels.size()) {
        girl_.indexedPixels.assign(640U * 400U, 0U);
        girl_.alpha.assign(640U * 400U, 0U);
    } else {
        std::fill(girl_.indexedPixels.begin(), girl_.indexedPixels.end(), 0U);
        std::fill(girl_.alpha.begin(), girl_.alpha.end(), 0U);
    }
    std::size_t changed = 0;
    auto put = [&](const std::string& resource, int x = 0, int y = 0) {
        return composeResourceSurface(state, resource,
                                      girl_.indexedPixels, girl_.alpha,
                                      640, 400, changed, x, y);
    };

    const auto putActor = [&](const std::string& resource) {
        if (!put(resource) || !loadGirlBank(0, resource)) return false;
        writeVariable(state,"PM2_PICTUER_NUM",0); // GIRL_PUT mask record
        return true;
    };

    std::string bodyResource = "GIRL" + std::to_string(age) +
                               (body == 2 ? "A2.PT1" : "A1.PT1");
    std::string breastResource;
    std::string dressResource;
    std::string faceResource;

    // WIDGIRL.ASM::GIRL_PUT -> PICTUER.ASM::PT_GIRL_DAMEG:
    //   PT_GIRL_WALL60X -> PT_GIRL_SLEEP_BED -> copy ARA003 (60x200)
    //   to physical VRAM (20 bytes, 200).  PATTAN_PTX uses source
    //   column-major (x-byte, y) crop VRPX=0, VRPY=200 and writes the
    //   60-byte virtual page at x=0/38. The completed source operation is
    //   committed below to the selected hardware write page; the semantic
    //   girl snapshot is retained only for diagnostics/save compatibility.
    assignGirlPatternTarget(damage == 0 ? 1 : 3);
    if (damage != 0) {
        bodyResource = "GIRL10X1.PT1";
        if (!loadGirlBank(0, "FRMMAINM.PT1", "FRMMAINR.PT1") ||
            !loadGirlBank(5, bodyResource)) return false;
        writeVariable(state,"PM2_PICTUER_NUM",0); // PT_GIRL_SLEEP_BED
        try {
            const auto middle = ClassicPt1Decoder::decode(
                provider_.resources().read("FRMMAINM.PT1"), "FRMMAINM.PT1");
            const auto right = ClassicPt1Decoder::decode(
                provider_.resources().read("FRMMAINR.PT1"), "FRMMAINR.PT1");
            const auto bed = ClassicPt1Decoder::decode(
                provider_.resources().read(bodyResource), bodyResource);
            if (middle.parts.size() != 1U || right.parts.size() != 1U ||
                middle.parts[0].x != 20 || middle.parts[0].y != 0 ||
                middle.parts[0].widthBytes != 38 || middle.parts[0].height != 400 ||
                right.parts[0].x != 58 || right.parts[0].y != 0 ||
                right.parts[0].widthBytes != 22 || right.parts[0].height != 400 ||
                bed.parts.size() != 2U ||
                bed.parts[0].attribute != Pt1Attribute::Mask ||
                bed.parts[1].attribute != Pt1Attribute::Compressed ||
                bed.parts[0].x != bed.parts[1].x ||
                bed.parts[0].y != bed.parts[1].y ||
                bed.parts[0].widthBytes != bed.parts[1].widthBytes ||
                bed.parts[0].height != bed.parts[1].height) {
                setPatternError(state, 120, "GR09 source wall/bed PT1 geometry mismatch");
                return false;
            }
            const std::array<const Pt1File*, 2> wallFiles = {&middle, &right};
            int virtualX = 0;
            for (const auto* wall : wallFiles) {
                const auto& part = wall->parts.front();
                // VRPY=200 crops the second half of each 400-scanline column.
                for (int row = 0; row < 200; ++row) {
                    for (int col = 0; col < static_cast<int>(part.widthBytes) * 8; ++col) {
                        const auto src = static_cast<std::size_t>(200 + row) *
                                             wall->image.width +
                                         static_cast<std::size_t>(part.x) * 8 + col;
                        const auto dst = static_cast<std::size_t>(200 + row) * 640 +
                                         160 + virtualX + col;
                        girl_.indexedPixels[dst] = wall->image.pixels[src] & 0x0fU;
                        girl_.alpha[dst] = 255U;
                        ++changed;
                    }
                }
                virtualX += static_cast<int>(part.widthBytes) * 8;
            }
            // The ASM virtual buffer is 60 bytes wide.  ARA003 x0 gets
            // copied to physical x20 bytes; 38+22 source columns fill it.
            if (virtualX != 480) {
                setPatternError(state, 120, "GR09 reconstructed wall width mismatch");
                return false;
            }
            const auto& mask = bed.parts[0];
            const auto& image = bed.parts[1];
            // MASK_PTF(-20,-200) is in PC-98 BYTE columns and scanlines,
            // relative to ARA003.  Following the copy's +20 byte,+200 line
            // anchor, destination pixels equal the original record (x,y).
            for (int row = 0; row < image.height; ++row) {
                for (int byteX = 0; byteX < image.widthBytes; ++byteX) {
                    const auto maskByte = mask.data[static_cast<std::size_t>(byteX) *
                                                    mask.height + row];
                    for (int bit = 0; bit < 8; ++bit) {
                        const int x = (static_cast<int>(image.x) + byteX) * 8 + bit;
                        const int y = static_cast<int>(image.y) + row;
                        if (x < 160 || x >= 640 || y < 200 || y >= 400) {
                            setPatternError(state, 120, "GR09 bed escapes 60-byte copy rectangle");
                            return false;
                        }
                        const auto di = static_cast<std::size_t>(y) * 640 + x;
                        const auto si = static_cast<std::size_t>(y) *
                                            bed.image.width + x;
                        const bool keep = (maskByte & (0x80U >> bit)) != 0;
                        const std::uint8_t before = keep ? girl_.indexedPixels[di] : 0U;
                        girl_.indexedPixels[di] = static_cast<std::uint8_t>(
                            (before | bed.image.pixels[si]) & 0x0fU);
                        girl_.alpha[di] = 255U;
                        ++changed;
                    }
                }
            }
        } catch (const std::exception& error) {
            setPatternError(state, 120,
                            std::string("GR09 damaged girl wall/bed: ") + error.what());
            return false;
        }
    } else {
        // PICTUER::PT_GIRL_FULL -> PT_GIRL_WALL draws FRMMAINM and ROOM_PIC
        // into ARA001 BEFORE the body, then copies the complete 38x400 byte
        // rectangle to CRT x=20. Keeping the previous CRT under transparent
        // actor pixels leaves stale clothing and dialogue/background lines.
        writeVariable(state, "PM2_PIC_NUMBER", readVariable(state, "ROOM_PIC"));
        const auto room = sceneryResource(readVariable(state, "ROOM_PIC"));
        if (!loadGirlBank(0, "FRMMAINM.PT1", room) ||
            !put("FRMMAINM.PT1") || (!room.empty() && !put(room, 46 * 8, 34)))
            return false;
        if (!putActor(bodyResource)) {
            bodyResource = "GIRL" + std::to_string(age) + "A1.PT1";
            if (!putActor(bodyResource)) return false;
        }
    }

    if (damage == 0 && breast != 0) {
        breastResource = "GIRL" + std::to_string(age) +
                         (body == 2 ? "B2.PT1" : "B1.PT1");
        if (!putActor(breastResource)) return false;
    }

    std::vector<std::string> faces;
    if (damage == 0 && face == 5) {
        faces.push_back("GIRL" + std::to_string(age) + (age <= 14 ? "FB.PT1" : "F5.PT1"));
        faces.push_back("GIRL" + std::to_string(age) + (age <= 14 ? "F5.PT1" : "FB.PT1"));
    } else if (damage == 0) {
        faces.push_back("GIRL" + std::to_string(age) + "F" + std::to_string(face) + ".PT1");
    }
    if (damage == 0 && face != 1) faces.push_back("GIRL" + std::to_string(age) + "F1.PT1");
    if (damage == 0) {
        for (const auto& candidate : faces) {
            if (putActor(candidate)) { faceResource = candidate; break; }
        }
    }
    if (damage == 0 && faceResource.empty()) return false;

    // PICTUER.ASM PT_GIRL_FULL draws the face before the adjusted dress.
    if (damage == 0 && dress != 0) {
        const char code = dress <= 9 ? static_cast<char>('0' + dress)
                                      : static_cast<char>('A' + dress - 10);
        const auto base = std::string("DR") + code + "X" + std::to_string(age) +
                          (dressBody == 2 ? "A2.PT1" : "A1.PT1");
        const auto developed = std::string("DR") + code + "X" + std::to_string(age) +
                               (dressBody == 2 ? "B2.PT1" : "B1.PT1");
        if (dress == 2 && dressBreast != 0) {
            dressResource = developed;
            if (!putActor(dressResource)) return false;
        } else {
            dressResource = base;
            if (!putActor(dressResource)) return false;
            if (dressBreast != 0 && !putActor(developed)) return false;
        }
    }

    girl_.active = true;
    girl_.operation = operation;
    girl_.age = age;
    girl_.body = body;
    girl_.face = face;
    girl_.breast = breast;
    girl_.dress = dress;
    girl_.damage = damage;
    girl_.bodyResource = bodyResource;
    girl_.faceResource = faceResource;
    girl_.breastResource = breastResource;
    girl_.dressResource = dressResource;
    girl_.sourceScript = state.sourceScript;
    girl_.sourceLine = state.sourceLine;
    if (damage == 0) {
        // PT_GIRL_FULL_COPY_AS copies exactly x=20..57 (graph bytes).
        for (int y = 0; y < 400; ++y) {
            const auto row = static_cast<std::size_t>(y) * 640U;
            std::fill_n(girl_.alpha.begin() + row, 160, 0U);
            std::fill_n(girl_.alpha.begin() + row + 464, 176, 0U);
        }
    }
    const auto copy = actorCopy(damage);
    stageCopy(copy, girl_.indexedPixels);
    writeVariable(state, "PM2_WWGIRL_ACTIVE", 1);
    writeVariable(state, "PM2_WWGIRL_OPERATION", operation);
    writeVariable(state, "PM2_WWGIRL_AGE", age);
    // PT_GIRL_FULL alone writes PIC_NOW_GIRL_BODY_AGE. The bed routine
    // does not replace that resident word.
    if (damage == 0) writeVariable(state, "PM2_WWGIRL_SHOWN_AGE", age);
    writeVariable(state, "PM2_WWGIRL_BODY", body);
    writeVariable(state, "PM2_WWGIRL_FACE", face);
    writeVariable(state, "PM2_WWGIRL_BREAST", breast);
    writeVariable(state, "PM2_WWGIRL_DRESS", dress);
    writeVariable(state, "PM2_WWGIRL_DAMEG", damage);
    writeVariable(state, "PM2_WWGIRL_PIXEL_COUNT", static_cast<std::int32_t>(changed));
    writeStringVariable(state, "PM2_WWGIRL_BODY_RESOURCE", bodyResource);
    writeStringVariable(state, "PM2_WWGIRL_FACE_RESOURCE", faceResource);
    writeStringVariable(state, "PM2_WWGIRL_BREAST_RESOURCE", breastResource);
    writeStringVariable(state, "PM2_WWGIRL_DRESS_RESOURCE", dressResource);
    if (smooth) return true; // GIRL_LL_MODE defers MOVEVR until the fade-out ends.
    if (!overlap) {
        return transferCopy(copy, damage == 0 ? "WIDGIRL/PT_GIRL_FULL"
                                              : "WIDGIRL/PT_GIRL_DAMEG",
                            -1, false);
    }
    writeVariable(state, "PM2_TIMER1_REMAINING", 0);
    writeVariable(state, "PM2_TIMER1_ACTIVE", 0);
    writeVariable(state, "PM2_WWGIRL_DRAW_PENDING", 1);
    writeVariable(state, "PM2_WWGIRL_DRAW_OPERATION", operation);
    writeVariable(state, "PM2_WWGIRL_DRAW_PIC", pictureSelector);
    return continueOverlap(damage, 0);
}

bool Pc98ScriptSession::loadGeneratedPattern(PmBasicAbiState& state,
                                            std::string resource,
                                            bool append) {
    const auto savedOrigin = state.callOrigin;
    auto savedArguments = std::move(state.stringArguments);
    auto savedExpressions = std::move(state.argumentExpressions);
    state.callOrigin = PmBasicAbiCallOrigin::HostGenerated;
    state.stringArguments = {std::move(resource)};
    state.argumentExpressions = state.stringArguments;
    const auto restore = [&]() {
        state.callOrigin = savedOrigin;
        state.stringArguments = std::move(savedArguments);
        state.argumentExpressions = std::move(savedExpressions);
    };
    try {
        const auto loaded = loadPattern(state, append);
        restore();
        return loaded;
    } catch (...) {
        restore();
        throw;
    }
}

// C1PATCLR terminates the current record list. Keep generation tracking
// in one place so a captured record cannot survive a replacement.
static void resetPatternRecords(auto& bank) {
    const auto generation = bank.generation;
    bank = {};
    bank.generation = generation == std::numeric_limits<std::uint64_t>::max()
                          ? 1U
                          : generation + 1U;
}

static std::string sourcePatternName(std::string name) {
    // PAT_FLNSET accepts dots in DOS relative components, then stops at
    // the next dot once it has started copying the extension.
    for (std::size_t i = 0; i + 1U < name.size(); ++i) {
        if (name[i] != '.') continue;
        if (name[i + 1U] == '.' || name[i + 1U] == '\\') {
            ++i;
            continue;
        }
        const auto suffix = name.find('.', i + 2U);
        if (suffix != std::string::npos) name.resize(suffix);
        break;
    }
    return name;
}

bool Pc98ScriptSession::loadPattern(PmBasicAbiState& state, bool append) {
    if (state.callOrigin == PmBasicAbiCallOrigin::Source &&
        (hostWaitResumeNative_ == "PTLD" || hostWaitResumeNative_ == "PTLA") &&
        readVariable(state, "PM2_MSWWAT_DISK_ERROR_RESUME") != 0 &&
        readVariable(state, "PM2_MSWWAT_DISK_ERROR_PENDING") != 0) {
        hostWaitResumeNative_.clear();
        if (readVariable(state, "PM2_WIDDISK_BACKUP_ACTIVE") != 0) {
            const auto errorText = runtime_.stringVariable("PM2_PT_LAST_ERROR_TEXT");
            restorePatternRecords(state, 24, 0, 1);
            setPatternError(state, 120, errorText);
            writeVariable(state, "PM2_WIDDISK_BACKUP_ACTIVE", 0);
        }
        writeVariable(state, "PM2_MSWWAT_DISK_ERROR_RESUME", 0);
        writeVariable(state, "PM2_MSWWAT_DISK_ERROR_PENDING", 0);
        return false;
    }
    if (!validPatternBank(selectedPatternBank_)) {
        setPatternError(state, 121, "PT1 bank is outside BNKNUM tables");
        return false;
    }
    const bool sourceReplace =
        !append && state.callOrigin == PmBasicAbiCallOrigin::Source;
    if (sourceReplace) {
        // PP_PTLD clears the selected bank before C1PATLDA attempts I/O.
        resetPatternRecords(selectedPatternBank());
    }
    std::string name;
    if (state.callOrigin == PmBasicAbiCallOrigin::Source) {
        // PP_PTLD/PP_PTLA -> C1PATLDA -> PAT_FLNSET: LODSB from DS:SI,
        // up to PATH_STRING_LEN=32, with a byte below space ending the name.
        // No fallback to the register's previous host string mirror.
        if (!state.readGuestByte)
            throw Error("PTLD/PTLA requires guest DATA");
        const auto address = static_cast<std::uint16_t>(state.si);
        for (unsigned i = 0; i < 32U; ++i) {
            const auto byte = state.readGuestByte(static_cast<std::uint16_t>(address + i));
            if (byte < 0x20U) break;
            name.push_back(static_cast<char>(byte));
        }
        name = sourcePatternName(std::move(name));
    } else if (!state.stringArguments.empty()) {
        name = state.stringArguments.front();
    } else {
        name = readStringVariable(state, "SI");
    }
    const auto resource = resolvePatternFilename(name);
    if (resource.empty()) {
        setPatternError(state, 120, "PT1 filename is empty");
        return false;
    }

    const auto publishSuccess = [&] {
        writeVariable(state, "PM2_PT_LAST_ERROR", 0);
        writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", {});
        writeStringVariable(state, "PM2_PT_LAST_RESOURCE", resource);
        writeStringVariable(state, "PM2_PT_SOURCE_SCRIPT", state.sourceScript);
        writeVariable(state, "PM2_PT_SOURCE_LINE",
                      static_cast<std::int32_t>(state.sourceLine));
    };
    bool fileReadFailed = false;
    try {
        const auto& resources = provider_.resources();
        std::optional<ResourceLocation> location;
        try {
            location = resources.locate(resource);
        } catch (...) {
            fileReadFailed = true;
            throw;
        }
        // KS2TBL banks 0..24 use PRSEND - PRSTOP. All these end
        // offsets are within DKLOAD's FFFE segment bound.
        std::optional<std::size_t> looseLimit;
        if (state.callOrigin == PmBasicAbiCallOrigin::Source && location &&
            location->archiveName.empty() &&
            static_cast<std::size_t>(selectedPatternBank_) <
                kPt1BankCapacities.size()) {
            auto remaining =
                kPt1BankCapacities[static_cast<std::size_t>(selectedPatternBank_)];
            const auto& bank = selectedPatternBank();
            for (const auto& record : bank.records) {
                const auto& part = bank.files.at(record.fileIndex).parts.at(record.partIndex);
                const auto recordBytes = part.recordSizeInBank();
                if (!recordBytes) throw Error("PT1 bank record has no encoded size");
                remaining -= std::min(remaining, *recordBytes);
                if (remaining == 0U) break;
            }
            looseLimit = remaining;
        }
        std::vector<std::uint8_t> bytes;
        try {
            bytes = resources.read(resource, looseLimit);
        } catch (...) {
            fileReadFailed = true;
            throw;
        }
        const bool terminalOnly = bytes.size() == 12U &&
            bytes[0] == 0 && bytes[1] == 0 &&
            bytes[10] == 0 && bytes[11] == 0;
        if (state.callOrigin == PmBasicAbiCallOrigin::Source &&
            (bytes.empty() || terminalOnly)) {
            // HEADMEMCLR leaves a zero-attribute record at the append
            // position. After a successful empty read, PARTSCH still finds
            // that terminator. No new resource record needs checkpointing.
            publishSuccess();
            return true;
        }
        auto decoded = ClassicPt1Decoder::decode(bytes, resource);
        // Keep the decoded prefix for checkpoint restore. A subsequent full
        // read could expose records that were beyond the bank's byte limit.
        decoded.resourceSubset = looseLimit && bytes.size() == *looseLimit;
        const bool paletteFile = !decoded.parts.empty() &&
            decoded.parts.size() <= palette_.records.size() &&
            std::all_of(decoded.parts.begin(), decoded.parts.end(),
                [](const Pt1Part& part) {
                    return part.attribute == Pt1Attribute::Binary &&
                           part.data.size() == 96U;
                });
        if (paletteFile) {
            if (palette_.catalogResource != resource) {
                palette_.records = {};
            }
            palette_.catalogResource = resource;
            for (std::size_t record = 0; record < decoded.parts.size(); ++record) {
                Pc98PaletteTable sourcePalette;
                std::string paletteError;
                if (Pc98ResourceCatalog::decodePalette(
                        resource, static_cast<int>(record), 0,
                        decoded.parts[record], sourcePalette, paletteError)) {
                    palette_.records[record] = std::move(sourcePalette);
                } else {
                    palette_.records[record] = Pc98PaletteTable{};
                }
            }
        }
        auto& bank = selectedPatternBank();
        if (!append && !sourceReplace) {
            resetPatternRecords(bank);
        }
        const auto fileIndex = bank.files.size();
        bank.files.push_back(std::move(decoded));
        bank.resources.push_back(resource);
        const auto& file = bank.files.back();
        for (std::size_t partIndex = 0; partIndex < file.parts.size(); ++partIndex) {
            bank.records.push_back(PatternRecord{fileIndex, partIndex});
        }
        publishSuccess();
        return true;
    } catch (const std::exception& error) {
        setPatternError(state, 120,
                        std::string("PT1 load failed: ") + error.what());
        bool waitForDiskAck = false;
        if (fileReadFailed && state.callOrigin == PmBasicAbiCallOrigin::Source) {
            // DSKWID_ERR_MSG passes FLPNAM to WIDDISK_PATH. Retain the
            // source-form filename so the transient error window can print
            // the same name while its source-button wait is yielding.
            writeStringVariable(state, "PM2_DSKWID_ERR_FILENAME", resource);
            // WIDDISK WIDOPEN -> BACKSAVE clears bank 24 and captures
            // its complete 46-byte x 58-row underlay before waiting.
            // The wrapper saves/restores the caller's PT registers and bank.
            auto captureState = state;
            const auto callerBank = selectedPatternBank_;
            selectedPatternBank_ = 24;
            resetPatternRecords(selectedPatternBank());
            selectedPatternBank_ = callerBank;
            int backupRecord = -1;
            const bool captured = captureBackupRect(
                captureState, 24, 17, 175, 46, 58, backupRecord);
            writeVariable(state, "PM2_WIDDISK_BACKUP_ACTIVE", captured ? 1 : 0);
            // Capturing writes PT diagnostics. FILEREAD must return its
            // original error after the modal window closes.
            setPatternError(state, 120,
                            std::string("PT1 load failed: ") + error.what());
            // VMUSCR2 MSWWAT uses MUSWRD, not the raw mouse state.
            // A held button masked by a previous wait must not skip this one.
            if (interactive_) {
                const auto buttons = hostInput_.readDelayedMouseButtons();
                waitForDiskAck = !buttons.leftDown && !buttons.rightDown;
            }
            if (!waitForDiskAck)
                writeVariable(state, "PM2_WIDDISK_BACKUP_ACTIVE", 0);
        }
        if (waitForDiskAck) {
            // FILEREAD calls DSKWID_ERR_MSG before C1PATLDA returns its error.
            // That error window invokes WIDDISK operation 10, which enters
            // MSWWAT only while both effective buttons are off.
            writeVariable(state, "PM2_MSWWAT_DISK_ERROR_PENDING", 1);
            state.yield = true;
            state.repeatOnYield = true;
            state.yieldReason = "WIDDISK MSWWAT button wait";
        }
        return false;
    }
}

void Pc98ScriptSession::clearPattern(PmBasicAbiState& state) {
    if (!validPatternBank(selectedPatternBank_)) {
        setPatternError(state, 121, "PT1 bank is outside BNKNUM tables");
        return;
    }
    resetPatternRecords(selectedPatternBank());
    writeVariable(state, "PM2_PT_RECORD", -1);
    writeVariable(state, "PM2_PT_LAST_ERROR", 0);
    writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", {});
}

void Pc98ScriptSession::blitMaskedPattern(PmBasicAbiState& state,
                                         bool offsetDestination,
                                         bool useCropRegisters) {
    // MASK_PTX/MASK_PTF execute the mask and image in order. Each command
    // uses its own record header and the image runs even if the mask fails.
    const auto requestedRecord = state.cx;
    writeVariable(state, "PM2_PICTUER_NUM", static_cast<std::uint16_t>(requestedRecord));
    const auto cropX = useCropRegisters ? state.dx : -1;
    const auto cropY = useCropRegisters ? state.si : -1;
    const auto cropWidth = useCropRegisters ? state.di : -1;
    const auto cropHeight = useCropRegisters ? state.bp : -1;
    blitPattern(state, false, offsetDestination, 1, cropX, cropY,
                cropWidth, cropHeight, false, true);
    const bool appliedMask = readVariable(state, "PM2_PT_LAST_ERROR") == 0;
    state.cx = static_cast<std::uint16_t>(static_cast<std::uint16_t>(requestedRecord) + 1U);
    const auto imageRecord = state.cx;
    blitPattern(state, false, offsetDestination, 1, cropX, cropY,
                cropWidth, cropHeight);
    state.cx = requestedRecord;
    const bool appliedImage = readVariable(state, "PM2_PT_LAST_ERROR") == 0;
    if (appliedMask || appliedImage) {
        writeVariable(state, "PM2_PT_RECORD", requestedRecord);
        auto& target = patternDrawTarget_ == 3 ? girlBedBackground_ : patternDrawTarget_ ? virtualBackground_ : video_.legacyWritePage();
        target.record = requestedRecord;
    }
    writeVariable(state, "PM2_PT_MASK_RECORD", appliedMask ? requestedRecord : -1);
    writeVariable(state, "PM2_PT_IMAGE_RECORD", appliedImage ? imageRecord : -1);
    writeVariable(state, "PM2_PT_MASK_APPLIED", appliedMask ? 1 : 0);
}

void Pc98ScriptSession::blitPattern(PmBasicAbiState& state,
                                      bool masked,
                                      bool offsetDestination,
                                      std::int32_t forcedMode,
                                      std::int32_t clipXBytes,
                                      std::int32_t clipY,
                                      std::int32_t clipWidthBytes,
                                      std::int32_t clipHeight,
                                      bool overlapEffect, bool maskOnly) {
    if (!validPatternBank(selectedPatternBank_)) {
        setPatternError(state, 121, "PT1 bank is outside BNKNUM tables");
        return;
    }
    const auto* bank = findPatternBank(selectedPatternBank_);
    const auto requestedRecord = state.cx;
    if (bank == nullptr || requestedRecord < 0 ||
        static_cast<std::size_t>(requestedRecord) >= bank->records.size()) {
        setPatternOperationError(state,
                                 "PTX record is outside the selected PT1 bank");
        return;
    }

    auto imageRecord = requestedRecord;
    auto maskRecord = -1;
    const Pt1Part* maskPart = nullptr;
    auto reference = bank->records[static_cast<std::size_t>(requestedRecord)];
    if (reference.fileIndex >= bank->files.size()) {
        setPatternOperationError(state, "PTX file record is invalid");
        return;
    }
    const auto& file = bank->files[reference.fileIndex];
    if (reference.partIndex >= file.parts.size()) {
        setPatternOperationError(state, "PTX part record is invalid");
        return;
    }
    const auto* part = &file.parts[reference.partIndex];
    const CapturedVram* capturedVramRecord = nullptr;
    std::optional<Pt1Part> currentCapturedPart;
    if (!masked && !maskOnly) {
        const auto captured = bank->capturedFiles.find(reference.fileIndex);
        if (captured != bank->capturedFiles.end()) {
            try {
                currentCapturedPart = captured->second.readCurrent();
            } catch (const std::exception& error) {
                setPatternOperationError(
                    state, std::string("PTX captured VRAM record is invalid: ") +
                               error.what());
                return;
            }
            part = &*currentCapturedPart;
            capturedVramRecord = &captured->second;
        }
    }

    if (masked) {
        if (part->attribute != Pt1Attribute::Mask) {
            setPatternOperationError(state,
                                     "PTM record is not a mask record");
            return;
        }
        maskPart = part;
        const auto nextRecord = requestedRecord + 1;
        if (static_cast<std::size_t>(nextRecord) >= bank->records.size()) {
            setPatternOperationError(state,
                                     "PTM mask record has no image record");
            return;
        }
        const auto nextReference =
            bank->records[static_cast<std::size_t>(nextRecord)];
        if (nextReference.fileIndex >= bank->files.size() ||
            nextReference.partIndex >= bank->files[nextReference.fileIndex].parts.size()) {
            setPatternOperationError(state,
                                     "PTM mask/image records are not adjacent");
            return;
        }
        const auto& imagePart =
            bank->files[nextReference.fileIndex].parts[nextReference.partIndex];
        if ((imagePart.attribute != Pt1Attribute::Compressed &&
             imagePart.attribute != Pt1Attribute::Uncompressed) ||
            imagePart.x != part->x || imagePart.y != part->y ||
            imagePart.widthBytes != part->widthBytes ||
            imagePart.height != part->height) {
            setPatternOperationError(state,
                                     "PTM mask/image geometry does not match");
            return;
        }
        maskRecord = requestedRecord;
        imageRecord = nextRecord;
        reference = nextReference;
        part = &imagePart;
    }

    if (maskOnly ? part->attribute != Pt1Attribute::Mask
                 : (part->attribute != Pt1Attribute::Compressed &&
                    part->attribute != Pt1Attribute::Uncompressed)) {
        setPatternOperationError(state, maskOnly ? "PTM record is not a mask"
                                                 : "PTX record is not a drawable image part");
        return;
    }
    if (part->widthBytes == 0U || part->height == 0U ||
        (!maskOnly && !pt1ImagePixelAt(*part, 0U, 0U))) {
        setPatternOperationError(state, "PTX pattern record has invalid source planes");
        return;
    }

    auto& target = patternDrawTarget_ == 3 ? girlBedBackground_ : patternDrawTarget_ ? virtualBackground_ : video_.legacyWritePage();
    std::optional<IndexedAraRasterCache> virtualRaster;
    if (patternDrawTarget_) {
        virtualRaster.emplace(video_, patternDrawTarget_ == 3 ? girlBedBackground_ : virtualBackground_,
                                  patternDrawTarget_ == 3 ? Pc98Ara::Ara003 : Pc98Ara::Ara001);
    }
    const auto surfaceWidth = target.width;
    const auto surfaceHeight = target.height;
    if (surfaceWidth <= 0 || surfaceHeight <= 0 ||
        target.indexedPixels.size() !=
            static_cast<std::size_t>(surfaceWidth) *
                static_cast<std::size_t>(surfaceHeight) ||
        target.alpha.size() != target.indexedPixels.size()) {
        setPatternOperationError(state, "PT1 draw target surface is invalid");
        return;
    }
    const GraphBytePoint partHeader{
        static_cast<std::int32_t>(part->x),
        static_cast<std::int32_t>(part->y)};
    const auto sourceOrigin = toGraphPixelPoint(partHeader);
    if (!sourceOrigin) {
        setPatternOperationError(state, "PTX part origin exceeds pixel coordinate range");
        return;
    }
    const auto partWidth = static_cast<int>(part->widthBytes) * 8;
    const auto partHeight = static_cast<int>(part->height);
    // C1PATPUTOFF uses the PT1 record's own origin as the destination base.
    // This is what lets PTGT(x,y,...) followed by PTF(0,0,record) restore the
    // captured rectangle in-place. Ordinary PTX/PTM use caller coordinates
    // directly and ignore the record origin for destination placement.
    const auto destinationBytes = resolveGraphDestination(
        offsetDestination ? DestinationMode::CallerPlusPartHeader
                          : DestinationMode::CallerAbsolute,
        {state.ax, state.bx}, partHeader);
    if (!destinationBytes) {
        setPatternOperationError(state, "PTX destination byte coordinate overflow");
        return;
    }
    const auto destinationPixels = toGraphPixelPoint(*destinationBytes);
    if (!destinationPixels) {
        setPatternOperationError(state, "PTX destination exceeds pixel coordinate range");
        return;
    }
    // PTMD selects the source overlap effect (MY_PUT_MODE/BBOVLP); it does
    // not change normal PTX from replace to pixel-wise OR. Native operations
    // choose their pixel combine mode explicitly through forcedMode.
    // PARTST dispatches uncompressed images directly to VRMPT, even with
    // PRSOPE=1. Only the compressed image goes through the OR decoder.
    const auto operationMode = forcedMode == 1 &&
        (masked || maskOnly || part->attribute == Pt1Attribute::Compressed) ? 1 : 0;
    // C1PATGTA (PTGT) captures the full four VRAM planes, including zero
    // bits. The host's alpha map is only a presentation overlay: an uncovered
    // source pixel must still be restored, not skipped as PT1 transparency.
    // The live locator is checkpointed with the bank and resolves PARTST
    // bytes on each use; resource names remain diagnostics only.
    const bool legacyCapturedVram =
        !masked && !maskOnly && bank->legacyCapturedFiles.contains(reference.fileIndex);
    const bool capturedVram = capturedVramRecord != nullptr ||
                              legacyCapturedVram;
    // C1PLSVIW affects the decompressors. A raw image record goes through
    // VRMPT, which uses the full width and height from its header.
    const bool clipActive = (masked || part->attribute != Pt1Attribute::Uncompressed) &&
                            (clipXBytes >= 0 || clipY >= 0 ||
                             clipWidthBytes >= 0 || clipHeight >= 0);
    if (clipActive && (clipXBytes < 0 || clipY < 0 ||
                       clipWidthBytes <= 0 || clipHeight <= 0)) {
        setPatternOperationError(state, "PTMFX crop rectangle is invalid");
        return;
    }
    const int cropLeftBytes = clipActive
                                  ? std::min(clipXBytes,
                                             static_cast<int>(part->widthBytes))
                                  : 0;
    const int cropLeft = cropLeftBytes * 8;
    const int cropTop = clipActive ? std::min(clipY, partHeight) : 0;
    const int cropWidth = clipActive
                              ? std::min(clipWidthBytes,
                                         static_cast<int>(part->widthBytes) -
                                             cropLeftBytes) * 8
                              : partWidth;
    const int cropHeight = clipActive
                               ? std::min(clipHeight, partHeight - cropTop)
                               : partHeight;
    const int drawWidth = std::max(0, std::min(cropWidth, partWidth - cropLeft));
    const int drawHeight = std::max(0, std::min(cropHeight, partHeight - cropTop));
    std::optional<GraphByteCropPlacement> cropPlacement;
    if (drawWidth > 0 && drawHeight > 0) {
        cropPlacement = placeGraphCrop(
            {{0, 0}, static_cast<std::int32_t>(part->widthBytes),
             static_cast<std::int32_t>(part->height)},
            {{static_cast<std::int32_t>(cropLeftBytes),
              static_cast<std::int32_t>(cropTop)},
             static_cast<std::int32_t>(drawWidth / 8),
             static_cast<std::int32_t>(drawHeight)},
            *destinationBytes);
        if (!cropPlacement) {
            setPatternOperationError(state, "PTMFX crop exceeds source record bounds");
            return;
        }
    }
    const int sourceCropX = cropPlacement
                                ? cropPlacement->source.origin.xBytes * 8
                                : cropLeft;
    const int sourceCropY = cropPlacement
                                ? cropPlacement->source.origin.yScanline
                                : cropTop;
    const auto drawDestination = cropPlacement
                                     ? toGraphPixelPoint(
                                           cropPlacement->destination)
                                     : destinationPixels;
    if (!drawDestination) {
        setPatternOperationError(state, "PTX cropped destination exceeds pixel coordinate range");
        return;
    }

    std::vector<std::uint8_t> capturedAlpha;
    if (capturedVram) {
        if (file.image.width == 0U || file.image.height == 0U ||
            file.image.alpha.size() !=
                static_cast<std::size_t>(file.image.width) * file.image.height ||
            sourceOrigin->xPixels < 0 || sourceOrigin->yScanline < 0 ||
            sourceOrigin->xPixels > static_cast<std::int32_t>(file.image.width) ||
            partWidth > static_cast<std::int32_t>(file.image.width) -
                            sourceOrigin->xPixels ||
            sourceOrigin->yScanline > static_cast<std::int32_t>(file.image.height) ||
            partHeight > static_cast<std::int32_t>(file.image.height) -
                             sourceOrigin->yScanline) {
            setPatternOperationError(
                state, "PTX captured source rectangle exceeds its compatibility coverage");
            return;
        }
        capturedAlpha.reserve(static_cast<std::size_t>(drawWidth) * drawHeight);
        for (int row = 0; row < drawHeight; ++row) {
            const auto sourceRow = sourceOrigin->yScanline + sourceCropY + row;
            const auto rowOffset = static_cast<std::size_t>(sourceRow) * file.image.width;
            for (int column = 0; column < drawWidth; ++column) {
                const auto sourceColumn = sourceOrigin->xPixels + sourceCropX + column;
                capturedAlpha.push_back(file.image.alpha[
                    rowOffset + static_cast<std::size_t>(sourceColumn)]);
            }
        }
    }
    const auto putOperation = maskOnly ? Pc98PutOperation::MaskAnd
        : masked ? Pc98PutOperation::MaskAndOr
        : operationMode == 1 ? Pc98PutOperation::Or
                             : Pc98PutOperation::Replace;
    std::size_t changed = 0U;
    bool overlapYield = false;
    const bool applyOverlap = overlapEffect && !masked && !maskOnly && !clipActive &&
                              ptmdOverlapMode_ == 1;
    if (applyOverlap) {
        const auto applyOverlapPhase = [&](int phase) {
            std::uint8_t mask = 0x7fU;
            for (int rotation = 0; rotation <= phase; ++rotation) {
                mask = static_cast<std::uint8_t>((mask >> 3U) | (mask << 5U));
            }
            auto rowMask = mask;
            for (int row = 0; row < drawHeight; ++row) {
                const auto sourceY = static_cast<std::size_t>(sourceCropY + row);
                const auto destinationY =
                    static_cast<std::int64_t>(drawDestination->yScanline) + row;
                for (int column = 0; column < drawWidth; ++column) {
                        const auto sourceX =
                            static_cast<std::size_t>(sourceCropX + column);
                        const auto dot = static_cast<std::uint8_t>(
                            0x80U >> (sourceX & 7U));
                        auto byteMask = rowMask;
                        if (part->attribute == Pt1Attribute::Compressed) {
                            // PLSMDE=1 MTXVRF_OL_KVM walks a full column
                            // before advancing x. AH keeps its rotation across
                            // columns, with two ROLs after every source byte.
                            const auto rotation = static_cast<unsigned>(
                                2 * (column / 8) * drawHeight) & 7U;
                            if (rotation != 0U) {
                                byteMask = static_cast<std::uint8_t>(
                                    (byteMask << rotation) |
                                    (byteMask >> (8U - rotation)));
                            }
                        }
                        if ((byteMask & dot) != 0U) continue;
                        const auto destinationX =
                            static_cast<std::int64_t>(drawDestination->xPixels) + column;
                        // VRMPT's overlap path reaches PLNSET_OL_KVM, whose
                        // STOSB copies each row linearly in the 80-byte plane.
                        // Thus a source byte beyond x=79 continues at x=0 of
                        // the next scanline, just like VRAMPUT_PLN.
                        const auto targetOffsetSigned =
                            destinationY * target.width + destinationX;
                        if (targetOffsetSigned < 0 ||
                            static_cast<std::uint64_t>(targetOffsetSigned) >=
                                target.indexedPixels.size()) {
                            continue;
                        }
                        const auto sourceColor = pt1ImagePixelAt(*part, sourceX, sourceY);
                        if (!sourceColor) {
                            throw Error("PTMD overlap source pixel is outside its PT1 part");
                        }
                        const auto targetIndex =
                            static_cast<std::size_t>(targetOffsetSigned);
                        target.indexedPixels[targetIndex] = static_cast<std::uint8_t>(
                            (target.indexedPixels[targetIndex] & 0xf0U) |
                            (*sourceColor & 0x0fU));
                        target.alpha[targetIndex] = capturedAlpha.empty()
                            ? 255U
                            : capturedAlpha[static_cast<std::size_t>(row) *
                                                drawWidth + column];
                        ++changed;
                }
                // MTXVRF_OL's ordinary (PLSMDE=0) transfer rotates its
                // pixel mask once after each scanline, not after each byte.
                rowMask = static_cast<std::uint8_t>((rowMask << 2U) |
                                                    (rowMask >> 6U));
            }
        };

        const bool pending = readVariable(state, "PM2_PT_OVERLAP_PENDING") != 0;
        if (interactive_ && pending &&
            readVariable(state, "PM2_TIMER1_REMAINING") > 0) {
            state.yield = true;
            state.repeatOnYield = true;
            state.yieldReason = "PTMD overlap mask pacing";
            return;
        }
        if (interactive_) {
            if (!pending) {
                writeVariable(state, "PM2_TIMER1_REMAINING", 0);
                writeVariable(state, "PM2_TIMER1_ACTIVE", 0);
                writeVariable(state, "PM2_PT_OVERLAP_PENDING", 1);
                // VCXRTW_OL's TMVSET(0) makes phase 0 immediate. Its
                // first OVLAP_WAIT is also immediate, so phase 1 is
                // published before the first four-tick wait.
                applyOverlapPhase(0);
                applyOverlapPhase(1);
                writeVariable(state, "PM2_PT_OVERLAP_PHASE", 2);
                writeVariable(state, "PM2_TIMER1_REMAINING", 4);
                writeVariable(state, "PM2_TIMER1_ACTIVE", 1);
                overlapYield = true;
            } else {
                const auto phase = readVariable(state, "PM2_PT_OVERLAP_PHASE");
                if (phase < 2 || phase > 8) {
                    setPatternOperationError(state,
                                             "PTMD overlap phase is invalid");
                    return;
                }
                if (hostWaitResumeNative_ == "PTX" ||
                    hostWaitResumeNative_ == "PTF") {
                    hostWaitResumeNative_.clear();
                }
                if (phase == 8) {
                    writeVariable(state, "PM2_PT_OVERLAP_PENDING", 0);
                    writeVariable(state, "PM2_PT_OVERLAP_PHASE", 0);
                    writeVariable(state, "PM2_TIMER1_REMAINING", 4);
                    writeVariable(state, "PM2_TIMER1_ACTIVE", 1);
                    changed = 0U;
                    const auto firstPixel =
                        static_cast<std::int64_t>(drawDestination->yScanline) *
                            target.width +
                        drawDestination->xPixels;
                    for (int row = 0; row < drawHeight; ++row) {
                        for (int column = 0; column < drawWidth; ++column) {
                            const auto targetOffset = firstPixel +
                                static_cast<std::int64_t>(row) * target.width +
                                column;
                            if (targetOffset >= 0 &&
                                static_cast<std::uint64_t>(targetOffset) <
                                    target.indexedPixels.size()) {
                                ++changed;
                            }
                        }
                    }
                } else {
                    applyOverlapPhase(phase);
                    writeVariable(state, "PM2_PT_OVERLAP_PHASE", phase + 1);
                    writeVariable(state, "PM2_TIMER1_REMAINING", 4);
                    writeVariable(state, "PM2_TIMER1_ACTIVE", 1);
                    overlapYield = true;
                }
            }
        } else {
            for (int phase = 0; phase < 8; ++phase) applyOverlapPhase(phase);
            writeVariable(state, "PM2_PT_OVERLAP_PENDING", 0);
            writeVariable(state, "PM2_PT_OVERLAP_PHASE", 0);
            writeVariable(state, "PM2_TIMER1_REMAINING", 4);
            writeVariable(state, "PM2_TIMER1_ACTIVE", 1);
        }
    } else {
        try {
            changed = Pc98VideoCommands::put(
                target, *part, maskPart,
                Pc98PutRequest{
                    Pc98PixelRect{Pc98PixelX{static_cast<std::uint32_t>(sourceCropX)},
                                  static_cast<std::uint32_t>(sourceCropY),
                                  static_cast<std::uint32_t>(drawWidth),
                                  static_cast<std::uint32_t>(drawHeight)},
                    Pc98VideoPoint{drawDestination->xPixels,
                                   drawDestination->yScanline},
                    putOperation, 0x0fU, true},
                capturedAlpha);
        } catch (const std::exception& error) {
            setPatternOperationError(
                state, std::string("PTX video command failed: ") + error.what());
            return;
        }
    }

    // A captured backing region may restore the last opaque host pixel back
    // to its prior transparent state. Recompute the layer's visibility instead
    // of leaving an active phantom backing after window close.
    target.active = capturedVram
        ? std::any_of(target.alpha.begin(), target.alpha.end(),
                      [](std::uint8_t alpha) { return alpha != 0U; })
        : true;
    target.selectedBank = selectedPatternBank_;
    target.mode = operationMode;
    target.record = requestedRecord;
    target.destinationXBytes = destinationBytes->xBytes;
    target.destinationY = destinationBytes->yScanline;
    target.width = surfaceWidth;
    target.height = surfaceHeight;
    const auto surfacePixels = static_cast<std::size_t>(surfaceWidth) *
                               static_cast<std::size_t>(surfaceHeight);
    const auto visiblePixels = static_cast<std::size_t>(std::count_if(
        target.alpha.begin(), target.alpha.end(),
        [](std::uint8_t alpha) { return alpha != 0U; }));
    target.fullScreen = visiblePixels == surfacePixels;
    target.resource = bank->resources[reference.fileIndex];
    target.sourceScript = state.sourceScript;
    target.sourceLine = state.sourceLine;

    writeVariable(state, "PM2_PT_ACTIVE", target.active ? 1 : 0);
    writeVariable(state, "PM2_PT_RECORD", requestedRecord);
    writeVariable(state, "PM2_PT_MASK_RECORD", maskRecord);
    writeVariable(state, "PM2_PT_IMAGE_RECORD", imageRecord);
    writeVariable(state, "PM2_PT_MASK_APPLIED", maskRecord >= 0 ? 1 : 0);
    writeVariable(state, "PM2_PT_X", destinationBytes->xBytes);
    writeVariable(state, "PM2_PT_Y", destinationBytes->yScanline);
    writeVariable(state, "PM2_PT_WIDTH", partWidth);
    writeVariable(state, "PM2_PT_HEIGHT", partHeight);
    writeVariable(state, "PM2_PT_FULL_SCREEN", target.fullScreen ? 1 : 0);
    writeVariable(state, "PM2_PT_PAGE", patternDrawTarget_);
    writeVariable(state, "PM2_PT_LAYER", patternDrawTarget_);
    writeVariable(state, "PM2_PT_PIXEL_COUNT",
                  static_cast<std::int32_t>(changed));
    writeStringVariable(state, "PM2_PT_LAST_RESOURCE", target.resource);
    writeStringVariable(state, "PM2_PT_SOURCE_SCRIPT", state.sourceScript);
    writeVariable(state, "PM2_PT_SOURCE_LINE",
                  static_cast<std::int32_t>(state.sourceLine));
    writeVariable(state, "PM2_PT_LAST_ERROR", 0);
    writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", {});
    if (overlapYield) {
        state.yield = true;
        state.repeatOnYield = true;
        state.yieldReason = "PTMD overlap mask pacing";
    }
}


void Pc98ScriptSession::capturePatternRect(PmBasicAbiState& state) {
        // C1PATGTA captures a VRAM rectangle into the selected bank.  Store
        // the original x/y in the PT1 part header so the source offset putter
        // (PTF/PTMF) can restore it with a zero caller offset.
        const auto xBytes = state.ax;
        const auto y = state.bx;
        std::optional<IndexedAraRasterCache> virtualRaster;
        if (patternDrawTarget_) {
            virtualRaster.emplace(video_, patternDrawTarget_ == 3 ? girlBedBackground_ : virtualBackground_,
                                  patternDrawTarget_ == 3 ? Pc98Ara::Ara003 : Pc98Ara::Ara001);
        }
        const auto& captureSurface = patternDrawTarget_ == 3 ? girlBedBackground_ : patternDrawTarget_ ? virtualBackground_ : video_.legacyWritePage();
        const auto widthBytes = state.cx;
        const auto height = state.dx;
        writeVariable(state, "PM2_PT_LAST_FUNCTION", 5);
        writeVariable(state, "PM2_PT_CAPTURE_RECORD", -1);
        if (!validPatternBank(selectedPatternBank_) || widthBytes <= 0 ||
            height <= 0 || xBytes < 0 || y < 0 ||
            widthBytes > captureSurface.width / 8 ||
            xBytes > captureSurface.width / 8 - widthBytes ||
            height > captureSurface.height || y > captureSurface.height - height ||
            captureSurface.width <= 0 || captureSurface.height <= 0 ||
            captureSurface.indexedPixels.size() !=
                static_cast<std::size_t>(captureSurface.width) *
                    static_cast<std::size_t>(captureSurface.height) ||
            captureSurface.alpha.size() != captureSurface.indexedPixels.size()) {
            setPatternOperationError(state,
                                     "PTGT capture rectangle is outside PC-98 VRAM");
            state.ax = 1;
            return;
        }

        const auto captureDataBytes =
            static_cast<std::uint64_t>(widthBytes) * height * 4U;
        const auto captureAllocationBytes = 12U + captureDataBytes;
        if (captureDataBytes > std::numeric_limits<std::uint16_t>::max()) {
            setPatternOperationError(state,
                                     "PTGT capture exceeds the PARTST record length");
            state.ax = 1;
            return;
        }
        if (static_cast<std::size_t>(selectedPatternBank_) <
            kPt1BankCapacities.size()) {
            const auto& bank = selectedPatternBank();
            std::uint64_t usedBytes = 0U;
            for (const auto& record : bank.records) {
                if (record.fileIndex >= bank.files.size() ||
                    record.partIndex >= bank.files[record.fileIndex].parts.size()) {
                    setPatternOperationError(state,
                                             "PTGT selected bank has an invalid record");
                    state.ax = 1;
                    return;
                }
                const auto recordBytes =
                    bank.files[record.fileIndex].parts[record.partIndex]
                        .recordSizeInBank();
                if (!recordBytes) {
                    setPatternOperationError(state,
                                             "PTGT selected bank record has no encoded size");
                    state.ax = 1;
                    return;
                }
                usedBytes += *recordBytes;
            }
            const auto bankCapacity = kPt1BankCapacities[
                static_cast<std::size_t>(selectedPatternBank_)];
            if (usedBytes + captureAllocationBytes + 2U > bankCapacity) {
                setPatternOperationError(state,
                                         "PTGT selected PT1 bank is full");
                state.ax = 1;
                return;
            }
        }
        std::vector<std::pair<std::uint32_t, std::uint32_t>> occupied;
        for (const auto& [bankNumber, existingBank] : patternBanks_) {
            (void)bankNumber;
            for (const auto& [fileIndex, existingCapture] :
                 existingBank.capturedFiles) {
                (void)fileIndex;
                occupied.emplace_back(
                    existingCapture.offset(),
                    existingCapture.offset() + existingCapture.allocationBytes());
            }
        }
        // An event window can outlive its bank's PT1 record table. Keep its
        // raw PARTBUF allocation reserved while the source still needs it,
        // including after PTCLR drops the bank's captured-file index.
        const auto eventBackupOffset =
            readVariable(state, "PM2_EVENT_BACKUP_OFFSET");
        const auto eventBackupBytes =
            readVariable(state, "PM2_EVENT_BACKUP_BYTES");
        if (event_.hasBackup && eventBackupOffset >= 0 &&
            eventBackupBytes >= 12) {
            occupied.emplace_back(
                static_cast<std::uint32_t>(eventBackupOffset),
                static_cast<std::uint32_t>(eventBackupOffset + eventBackupBytes));
        }
        std::sort(occupied.begin(), occupied.end());
        std::uint64_t captureOffset = 0U;
        for (const auto& [begin, end] : occupied) {
            if (captureOffset + captureAllocationBytes <= begin) break;
            captureOffset = std::max<std::uint64_t>(captureOffset, end);
        }
        if (captureOffset + captureAllocationBytes > 65536U) {
            setPatternOperationError(state, "PTGT selected PARTBUF is full");
            state.ax = 1;
            return;
        }

        const Pc98ByteRect rectangle{
            Pc98ByteX{static_cast<std::uint32_t>(xBytes)},
            static_cast<std::uint32_t>(y),
            static_cast<std::uint32_t>(widthBytes),
            static_cast<std::uint32_t>(height)};
        std::optional<CapturedVram> capturedVram;
        try {
            capturedVram.emplace(patternDrawTarget_
                ? Pc98VideoCommands::capture(
                      video_, captureSurface,
                      static_cast<std::uint32_t>(captureOffset), rectangle)
                : Pc98VideoCommands::capture(
                      video_, video_.writePage(),
                      static_cast<std::uint32_t>(captureOffset), rectangle));
        } catch (const std::exception& error) {
            setPatternOperationError(
                state, std::string("PTGT source capture failed: ") + error.what());
            state.ax = 1;
            return;
        }

        Pt1File captured;
        captured.image.width = 640;
        captured.image.height = 400;
        captured.image.pixels.assign(640U * 400U, 0U);
        captured.image.alpha.assign(640U * 400U, 0U);
        for (int row = 0; row < height; ++row) {
            for (int byteX = 0; byteX < widthBytes; ++byteX) {
                for (int bit = 0; bit < 8; ++bit) {
                    const auto sourceX = (xBytes + byteX) * 8 + bit;
                    const auto sourceY = y + row;
                    const auto sourceIndex = static_cast<std::size_t>(sourceY) *
                                                 static_cast<std::size_t>(captureSurface.width) +
                                             static_cast<std::size_t>(sourceX);
                    const auto decodedIndex = static_cast<std::size_t>(sourceY) * 640U +
                                              static_cast<std::size_t>(sourceX);
                    captured.image.pixels[decodedIndex] =
                        static_cast<std::uint8_t>(captureSurface.indexedPixels[sourceIndex] & 0x0fU);
                    captured.image.alpha[decodedIndex] = captureSurface.alpha[sourceIndex];
                }
            }
        }
        captured.parts.push_back(capturedVram->readCurrent());
        auto& bank = selectedPatternBank();
        const auto fileIndex = bank.files.size();
        const auto record = static_cast<std::int32_t>(bank.records.size());
        const auto resource = std::string("PTGT(") + std::to_string(xBytes) +
                              "," + std::to_string(y) + "," +
                              std::to_string(widthBytes) + "," +
                              std::to_string(height) + ")";
        bank.files.push_back(std::move(captured));
        bank.resources.push_back(resource);
        bank.capturedFiles.emplace(fileIndex, std::move(*capturedVram));
        bank.records.push_back(PatternRecord{fileIndex, 0});
        writeVariable(state, "PM2_PT_CAPTURE_RECORD", record);
        writeVariable(state, "PM2_PT_RECORD", record);
        writeVariable(state, "PM2_PT_X", xBytes);
        writeVariable(state, "PM2_PT_Y", y);
        writeVariable(state, "PM2_PT_WIDTH", widthBytes * 8);
        writeVariable(state, "PM2_PT_HEIGHT", height);
        writeStringVariable(state, "PM2_PT_LAST_RESOURCE", resource);
        writeVariable(state, "PM2_PT_LAST_ERROR", 0);
        writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", {});
        state.ax = 0;
}

bool Pc98ScriptSession::captureBackupRect(PmBasicAbiState& state, int bankNumber,
                                           int xBytes, int y,
                                           int widthBytes, int height,
                                           int& record) {
    if (!validPatternBank(bankNumber) || widthBytes <= 0 || height <= 0 ||
        xBytes < 0 || y < 0 || xBytes >= 80 || y >= 400) {
        return false;
    }
    widthBytes = std::min(widthBytes, 80 - xBytes);
    height = std::min(height, 400 - y);
    if (widthBytes <= 0 || height <= 0) return false;

    const auto oldBank = selectedPatternBank_;
    const auto oldVirtualTarget = patternDrawTarget_;
    const auto oldAx = state.ax;
    const auto oldBx = state.bx;
    const auto oldCx = state.cx;
    const auto oldDx = state.dx;
    const auto oldPageBank = video_.legacyWritePage().selectedBank;
    bool success = false;
    try {
        selectedPatternBank_ = bankNumber;
        patternDrawTarget_ = false;
        video_.legacyWritePage().selectedBank = bankNumber;
        state.ax = xBytes;
        state.bx = y;
        state.cx = widthBytes;
        state.dx = height;
        capturePatternRect(state);
        success = state.ax == 0;
        record = readVariable(state, "PM2_PT_CAPTURE_RECORD");
    } catch (...) {
        selectedPatternBank_ = oldBank;
        patternDrawTarget_ = oldVirtualTarget;
        video_.legacyWritePage().selectedBank = oldPageBank;
        state.ax = oldAx;
        state.bx = oldBx;
        state.cx = oldCx;
        state.dx = oldDx;
        throw;
    }
    selectedPatternBank_ = oldBank;
    patternDrawTarget_ = oldVirtualTarget;
    video_.legacyWritePage().selectedBank = oldPageBank;
    state.ax = oldAx;
    state.bx = oldBx;
    state.cx = oldCx;
    state.dx = oldDx;
    return success && record >= 0;
}

void Pc98ScriptSession::restorePatternRecords(PmBasicAbiState& state, int bankNumber,
                                                int firstRecord, int count) {
    if (count <= 0) return;
    const auto* bank = findPatternBank(bankNumber);
    if (bank == nullptr || firstRecord < 0 ||
        static_cast<std::size_t>(firstRecord) > bank->records.size() ||
        static_cast<std::size_t>(count) >
            bank->records.size() - static_cast<std::size_t>(firstRecord)) {
        throw Error("PC-98 backup records are outside the selected PT1 bank");
    }

    std::vector<CapturedVram> records;
    records.reserve(static_cast<std::size_t>(count));
    for (int offset = 0; offset < count; ++offset) {
        const auto& reference = bank->records[
            static_cast<std::size_t>(firstRecord + offset)];
        const auto captured = bank->capturedFiles.find(reference.fileIndex);
        if (captured == bank->capturedFiles.end()) {
            throw Error("PC-98 backup record has no live PARTBUF locator");
        }
        records.push_back(captured->second);
    }
    auto& target = video_.legacyWritePage();
    (void)Pc98VideoWid::restoreCapturedRecords(target, records);
    // PARTST stores only the four physical VRAM planes. PTGT also retains the
    // host-side alpha projection in its PatternBank image; restore it beside
    // the physical pixels so closed windows do not become opaque rectangles.
    for (int offset = 0; offset < count; ++offset) {
        const auto& reference = bank->records[
            static_cast<std::size_t>(firstRecord + offset)];
        const auto captured = bank->capturedFiles.find(reference.fileIndex);
        if (captured == bank->capturedFiles.end()) continue;
        if (reference.fileIndex >= bank->files.size()) {
            throw Error("PC-98 backup record has no alpha projection");
        }
        const auto& image = bank->files[reference.fileIndex].image;
        const auto part = captured->second.readCurrent();
        const auto expectedAlphaSize = static_cast<std::size_t>(image.width) *
                                       static_cast<std::size_t>(image.height);
        const auto left = static_cast<std::size_t>(part.x) * 8U;
        const auto top = static_cast<std::size_t>(part.y);
        const auto width = static_cast<std::size_t>(part.widthBytes) * 8U;
        const auto height = static_cast<std::size_t>(part.height);
        if (image.width != static_cast<std::uint32_t>(target.width) ||
            image.height != static_cast<std::uint32_t>(target.height) ||
            image.alpha.size() != expectedAlphaSize ||
            left > static_cast<std::size_t>(target.width) ||
            width > static_cast<std::size_t>(target.width) - left ||
            top > static_cast<std::size_t>(target.height) ||
            height > static_cast<std::size_t>(target.height) - top) {
            throw Error("PC-98 backup alpha projection has invalid geometry");
        }
        for (std::size_t row = 0; row < height; ++row) {
            const auto sourceOffset = (top + row) * image.width + left;
            const auto targetOffset = (top + row) *
                                          static_cast<std::size_t>(target.width) +
                                      left;
            std::copy_n(image.alpha.begin() +
                            static_cast<std::ptrdiff_t>(sourceOffset),
                        width,
                        target.alpha.begin() +
                            static_cast<std::ptrdiff_t>(targetOffset));
        }
    }
    video_.legacyWritePage().selectedBank = selectedPatternBank_;
    writeVariable(state, "PM2_PT_LAST_ERROR", 0);
    writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", {});
}

void Pc98ScriptSession::captureTextWindowBackup(PmBasicAbiState& state,
                                                 int type) {
    if (!validTextWindow(type)) {
        throw Error("text backup window type is outside 1..19");
    }
    const auto backupActiveKey = textKey("BACKUP_ACTIVE", type);
    // WIDAREA_BACK (WIDTEXT.ASM:919-952) clears the selected bank and
    // captures live VRAM. Never restore the previous record before capture.
    const auto backupBank = kTextWindowPatternBanks[
        static_cast<std::size_t>(type)];
    if (readVariable(state, "PM2_TX_BACK_FLAG") != 0) {
        // Source returns without touching the shared backup bank or its records.
        return;
    }
    if (backupBank < 0) {
        writeVariable(state, textKey("BACKUP_BANK", type), -1);
        writeVariable(state, textKey("BACKUP_FIRST", type), -1);
        writeVariable(state, textKey("BACKUP_COUNT", type), 0);
        writeVariable(state, backupActiveKey, 0);
        return;
    }
    // WIDTEXT.ASM WIDAREA_BACK selects WINDOW_BAK_BANK and calls
    // C1PATCLR before C1PATGTA. Retaining old captures here exhausts the
    // shared PARTBUF, leaving later TXCLOSE calls with no saved pixels.
    // KS2TBL assigns text banks to VVVRAM/TEXTBUF/PARTBUF at distinct
    // offsets. Use the bank-owned encoded record storage as WIDGRAP does;
    // do not funnel all window backups through the generic PTGT PARTBUF.
    selectedPatternBank_ = backupBank;
    clearPattern(state);
    const auto x = readVariable(state, textKey("X", type));
    const auto y = readVariable(state, textKey("Y", type));
    const auto width = readVariable(state, textKey("WIDTH", type));
    const auto height = readVariable(state, textKey("HEIGHT", type));
    int firstRecord = -1;
    int count = 0;
    int record = -1;
    if (captureWindowBankRect(state, backupBank, std::max(0, x), std::max(0, y),
                          width, height, record)) {
        firstRecord = record;
        ++count;
    }

    const bool faceBackupEnabled =
        readVariable(state, textKey("FACE_BACKUP", type)) != 0 &&
        readVariable(state, "PM2_TX_BACK_FLAG") == 0;
    const auto faceWidth = readVariable(state, textKey("FACE_WIDTH", type));
    const auto faceHeight = readVariable(state, textKey("FACE_HEIGHT", type));
    if (faceBackupEnabled && faceWidth > 0 && faceHeight > 0) {
        record = -1;
        // WID_TEXT_LOCATE stores WINDOW_XFB/YFB as faceX-1/Y-8 for the
        // ordinary styles, and faceX-2/Y-18 for profile styles. XFL/YFL
        // remain the declared face-frame dimensions; do not expand this
        // capture beyond the source-owned rectangle.
        const auto frameX = readVariable(state, textKey("FACE_BACKUP_X", type));
        const auto frameY = readVariable(state, textKey("FACE_BACKUP_Y", type));
        if (captureWindowBankRect(state, backupBank, std::max(0, frameX),
                              std::max(0, frameY), faceWidth,
                              faceHeight, record)) {
            if (firstRecord < 0) firstRecord = record;
            ++count;
        }
    }
    // WIDAREA_BACK always finishes with C1PATBNK(NORMAL_BANK=0) after
    // capturing. Returning to the *caller's* bank is not source behavior;
    // it can make the next unqualified PTX use the previous scene's bank.
    selectedPatternBank_ = 0;
    video_.legacyWritePage().selectedBank = 0;
    writeVariable(state, "PM2_PTBK_BANK", 0);
    writeVariable(state, textKey("BACKUP_BANK", type), backupBank);
    writeVariable(state, textKey("BACKUP_FIRST", type), firstRecord);
    writeVariable(state, textKey("BACKUP_COUNT", type), count);
    writeVariable(state, backupActiveKey, count > 0 ? 1 : 0);
}

void Pc98ScriptSession::restoreTextWindowBackup(PmBasicAbiState& state,
                                                 int type) {
    if (!validTextWindow(type)) return;
    // WIDTEXT.ASM::WIDAREA_RESTOR shares WIDAREA_BACK's global disable flag.
    if (readVariable(state, "PM2_TX_BACK_FLAG") != 0) return;
    const auto bankNumber = kTextWindowPatternBanks[static_cast<std::size_t>(type)];
    if (bankNumber < 0) return;
    // WIDAREA_RESTOR selects the style's shared bank and issues C1PATPUT
    // for slot 0, then optionally slot 1. No per-window active gate and
    // no record consumption. PARTST.ASM::PATPUT_ERROR returns AX=1 on an
    // absent slot; WIDAREA_RESTOR continues to NORMAL_BANK regardless.
    selectedPatternBank_ = bankNumber;
    video_.legacyWritePage().selectedBank = bankNumber;
    const auto count = readVariable(state, textKey("FACE_BACKUP", type)) != 0 ? 2 : 1;
    for (int slot = 0; slot < count; ++slot) putLiveBackupSlot(state, bankNumber, slot);
    selectedPatternBank_ = 0;
    video_.legacyWritePage().selectedBank = 0;
    writeVariable(state, "PM2_PTBK_BANK", 0);
    writeVariable(state, textKey("SOURCE_RASTERIZED", type), 0);
}

// KS2TBL assigns different segments to different pattern banks (PARTBUF,
// VVVRAM, TEXTBUF, etc.). The existing PTGT scratch allocator flattens all
// captures into one 64 KiB PARTBUF, which cannot represent simultaneous
// WIDIVENT/WIDTEXT/WIDGRAP captures. Keep window captures as native encoded
// PT1 records in the *live* bank table, not private per-window snapshots.
// This preserves same-bank replacement and slot order; physical aliasing
// between distinct bank numbers is not implemented by this projection.
bool Pc98ScriptSession::captureWindowBankRect(PmBasicAbiState& state, int bankNumber,
                                               int xBytes, int y, int widthBytes,
                                               int height, int& slot) {
    const auto& source = video_.legacyWritePage();
    if (!validPatternBank(bankNumber) || xBytes < 0 || xBytes >= source.width / 8 ||
        y < 0 || y >= source.height || widthBytes <= 0 || height <= 0) return false;
    widthBytes = std::min(widthBytes, source.width / 8 - xBytes);
    height = std::min(height, source.height - y);
    const std::size_t planeSize = static_cast<std::size_t>(widthBytes) * height;
    if (planeSize * 4 > 65535 || source.indexedPixels.size() != static_cast<std::size_t>(source.width) * source.height ||
        source.alpha.size() != source.indexedPixels.size()) return false;
    Pt1File file;
    file.image.width = source.width; file.image.height = source.height;
    file.image.pixels.assign(source.indexedPixels.size(), 0);
    file.image.alpha.assign(source.alpha.size(), 0);
    Pt1Part part;
    part.attribute = Pt1Attribute::Uncompressed; part.rawAttribute = 1;
    part.x = xBytes; part.y = y; part.widthBytes = widthBytes; part.height = height;
    part.data.assign(planeSize * 4, 0);
    for (int dy = 0; dy < height; ++dy) for (int bx = 0; bx < widthBytes; ++bx) {
        for (int bit = 0; bit < 8; ++bit) {
            const auto pos = static_cast<std::size_t>(y + dy) * source.width + (xBytes + bx) * 8 + bit;
            const auto color = source.indexedPixels[pos] & 15;
            file.image.pixels[pos] = color; file.image.alpha[pos] = source.alpha[pos];
            for (int plane = 0; plane < 4; ++plane)
                if (color & (1 << plane)) part.data[plane * planeSize + static_cast<std::size_t>(bx) * height + dy] |= 0x80 >> bit;
        }
    }
    file.parts.push_back(std::move(part));
    auto& bank = patternBanks_[bankNumber];
    const auto fileIndex = bank.files.size();
    slot = static_cast<int>(bank.records.size());
    bank.files.push_back(std::move(file));
    bank.resources.push_back("PTGT(" + std::to_string(xBytes) + "," + std::to_string(y) + "," + std::to_string(widthBytes) + "," + std::to_string(height) + ")");
    // The checkpoint format already supports embedded uncompressed captures
    // with alpha. Reuse it instead of changing the save format.
    bank.legacyCapturedFiles.insert(fileIndex);
    bank.records.push_back(PatternRecord{fileIndex, 0});
    writeVariable(state, "PM2_PT_CAPTURE_RECORD", slot);
    writeVariable(state, "PM2_PT_LAST_ERROR", 0);
    return true;
}

void Pc98ScriptSession::putLiveBackupSlot(PmBasicAbiState& state, int bankNumber, int slot) {
    const auto* bank = findPatternBank(bankNumber);
    if (!bank || slot < 0 || static_cast<std::size_t>(slot) >= bank->records.size()) return;
    const auto& record = bank->records[static_cast<std::size_t>(slot)];
    if (bank->capturedFiles.contains(record.fileIndex)) {
        restorePatternRecords(state, bankNumber, slot, 1);
    } else {
        const auto oldAx = state.ax, oldBx = state.bx, oldCx = state.cx;
        const auto oldTarget = patternDrawTarget_;
        state.ax = 0; state.bx = 0; state.cx = slot;
        patternDrawTarget_ = false;
        blitPattern(state, false, true, 0);
        patternDrawTarget_ = oldTarget;
        state.ax = oldAx; state.bx = oldBx; state.cx = oldCx;
    }
}

void Pc98ScriptSession::captureWIDMULTBackups(PmBasicAbiState& state, int type,
                                                int itemCount, int xBytes,
                                                int y) {
    if (itemCount <= 0) return;
    constexpr int backupBank = 0;
    selectedPatternBank_ = backupBank;
    video_.legacyWritePage().selectedBank = backupBank;
    clearPattern(state);
    writeVariable(state, "PM2_PTBK_BANK", backupBank);
    writeVariable(state, "BACKSAVE_BANK", backupBank);
    writeVariable(state, "NORMAL_BANK", 0);
    writeVariable(state, "BACK_COUNT", 0);
    writeVariable(state, "BACK_SAVE_CNT", 0);
    int firstRecord = -1;
    int count = 0;
    const auto capture = [&](int x, int top, int width, int height) {
        int record = -1;
        writeVariable(state, "WIDLOCX", x);
        writeVariable(state, "WIDLOCY", top);
        writeVariable(state, "WIDBAK_TBL_XL[" + std::to_string(type) + "]",
                      width);
        writeVariable(state, "WIDBAK_TBL_YL[" + std::to_string(type) + "]",
                      height);
        const auto expectedRecord = readVariable(state, "BACK_COUNT");
        if (captureWindowBankRect(state, backupBank, x, top, width, height, record)) {
            if (record != expectedRecord) {
                throw Error("WIDMULT BACK_SAVE record is not the current source count");
            }
            if (firstRecord < 0) firstRecord = record;
            ++count;
            writeVariable(state, "BACK_COUNT", expectedRecord + 1);
            writeVariable(state, "BACK_SAVE_CNT", expectedRecord + 1);
        }
    };
    if (type < 1 || type > 5) throw Error("WIDMULT backup type outside 1..5");
    // ALL_AREA_BACK uses PAGE_RECMAX[0], not the current page's count.
    const int capacity = type == 1 ? 12 : type == 4 ? 10 : type == 5 ? 1 : 16;
    const int visibleCount = std::min(itemCount, capacity);
    auto anchor = [&](int index) -> Pc98GraphByteScanlineAnchor {
        if (type == 1) {
            if (index < 12) return Pc98WIDMULTShopLayout::productCells[static_cast<std::size_t>(index)];
            return {40, 208 - 62 * (index - 12)};
        }
        if (type == 5) return {xBytes < 0 ? item_.xBytes : xBytes, y < 0 ? item_.y : y};
        return Pc98WIDMULTItemLayout::controlCellAt(index,itemCount,item_.xBytes,item_.y);
    };
    for (int i = 0; i < visibleCount; ++i) {
        const auto pos = anchor(i);
        capture(pos.xBytes, pos.yScanline, type == 1 || type == 5 ? 19 : 16,
                type == 1 || type == 5 ? 62 : 42);
    }
    int loc = visibleCount;
    if (type != 5 && item_.cancelEnabled && loc < (type == 1 ? 16 : 18)) {
        const auto pos = anchor(loc++);
        capture(pos.xBytes + 5, pos.yScanline + 6, 13, 38);
    }
    if (type != 5 && itemCount > capacity && loc < (type == 1 ? 16 : 18)) {
        const auto pos = anchor(loc);
        capture(pos.xBytes + 5, pos.yScanline - 6, 13, 38);
        capture(pos.xBytes + 5, pos.yScanline + 28, 13, 38);
    }
    if (type != 5 && item_.functionEnabled) {
        capture(2, 160, 13, 38);
        capture(2, 194, 13, 38);
    }

    writeVariable(state, "PM2_WIDMULT_BACKUP_BANK", backupBank);
    writeVariable(state, "PM2_WIDMULT_BACKUP_FIRST", firstRecord);
    writeVariable(state, "PM2_WIDMULT_BACKUP_COUNT", count);
    writeVariable(state, "PM2_WIDMULT_BACKUP_TYPE", type);
    writeVariable(state, "PM2_WIDMULT_BACKUP_ACTIVE", count > 0 ? 1 : 0);
    writeVariable(state, "BACK_SAVE_CNT", count);
}

// WIDMULT.ASM WIDSHOW -> ITEMOPEN -> WIDFREAM.ASM BASE_MLUT_FLAME,
// WORD_PRINT / GOLD_PRINT / PARA_PRINT. Paint the source page, not a host overlay.
void Pc98ScriptSession::drawWIDMULTPage(PmBasicAbiState& state, int type, int count, bool controls) {
    if (count <= 0 || type < 1 || type > 5) return;
    auto& target = video_.legacyWritePage();
    const bool draw = !(logicOnlyRasterSkipForTesting_ && !interactive_) &&
        target.indexedPixels.size() == 640U * 400U && target.alpha.size() == target.indexedPixels.size();
    const bool source = state.callOrigin == PmBasicAbiCallOrigin::Source && state.writeStringVariable;
    // WIDSHOW executes conversions even if the host suppresses raster work.
    // Keep them in card order, not in a separate rendering/refresh pass.
    const auto publish = [&](std::uint16_t value, bool isGold) {
        if (!source) return;
        const auto bytes = asm98::decimalBufferWrites(value, isGold
            ? asm98::DecimalBufferMode::Compact : asm98::DecimalBufferMode::SignedCompact);
        state.writeStringVariable("__PM2_VALSTR", bytes);
        auto text = bytes.substr(0, bytes.find('\0'));
        if (isGold) text += "\x82\x66"; // UNITSTR(1), UNS02
        state.writeStringVariable("__PM2_STR_VAL_BUFF", text);
    };
    const auto* catalog = pc98VisualCatalog_.get();
    Pc98VideoFrameAssets assets;
    if (catalog) for (std::size_t i=0;i<4;++i) assets.multiCorners[i]=catalog->multiSelectFrameCorner(i);
    const int capacity = type==1?12:type==4?10:type==5?1:16;
    const int pageCount=(count+capacity-1)/capacity;
    const int page=std::clamp(readVariable(state,"PAGE_CURRENT"),0,pageCount-1);
    const auto anchor=[&](int slot)->Pc98GraphByteScanlineAnchor {
        if(type==1) return slot<12?Pc98WIDMULTShopLayout::productCells[static_cast<std::size_t>(slot)]:Pc98GraphByteScanlineAnchor{40,208-62*(slot-12)};
        if(type==5) return {item_.xBytes,item_.y};
        return Pc98WIDMULTItemLayout::controlCellAt(slot,count,item_.xBytes,item_.y);
    };
    const auto word=[&](std::string_view str,int x,int y){
        if(draw && !str.empty()) (void)Pc98VideoWid::rasterizeDirectVtxText(target,pc98GlyphAtlas_.get(),str,x,y,0,15,1);
    };
    const auto gold=[&](int value,int x,int y){
        publish(static_cast<std::uint16_t>(value), true);
        if (!draw) return;
        // WID_STR_GOLD: unsigned DECSTR, STRZTS, STRSPL, UNITSTR(1).
        // MGXTXT.ASM FONT_TABLE_G, 8x12, MITCOL=15.
        constexpr std::array<std::uint8_t,12> g{0,0,0x1e,0x33,0x60,0x60,0x6f,0x6b,0x63,0x73,0x3e,0};
        for(char ch:asm98::valstr(static_cast<std::uint16_t>(value))+"G"){
            const auto rows=ch=='G'?std::span<const std::uint8_t>(g):pc98MiniDigitRows(ch,true);
            for(int dy=0;dy<static_cast<int>(rows.size());++dy)for(int dx=0;dx<8;++dx){
                const int px=x*8+dx,py=y+dy;
                if(px>=0&&px<640&&py>=0&&py<400&&(rows[dy]&(0x80U>>dx))){const auto i=static_cast<std::size_t>(py)*640+px;target.indexedPixels[i]=15;target.alpha[i]=255;}
            }++x;
        }
    };
    for(int slot=0;slot<std::min(capacity,count-page*capacity);++slot){
        const auto pos=anchor(slot); const int x=pos.xBytes,y=pos.yScanline;
        const int index=page*capacity+slot;
        const auto key=[&](int table){return "ITEMID_TBL"+std::to_string(table)+"["+std::to_string(index)+"]";};
        const bool large=type==1||type==5;
        if(draw) Pc98VideoWid::drawGawaFrame(target,{x,y,large?19:16,large?62:42},true,assets,true);
        if(draw && catalog){auto icon=catalog->itemIcon(readVariable(state,key(2)));if(icon.image)(void)Pc98VideoGraph::rasterizeIcon(target,*icon.image,x+1,y+5,state.sourceScript,state.sourceLine);}
        word(readStringVariable(state,key(1)),x+(large?5:6),y+5);
        const auto detail=readStringVariable(state,key(4));
        if(type!=4)gold(readVariable(state,key(3)),x+(large?5:type==2&&!detail.empty()?10:6),y+23);
        if(type==2||type==4)word(readStringVariable(state,key(4)),x+6,y+21);
        if(large){
            const auto para=[&](int table,int px){word(readStringVariable(state,key(table)),px,y+39);const int v=static_cast<std::int16_t>(readVariable(state,key(table+1)));if(v){publish(static_cast<std::uint16_t>(v), false);word(std::to_string(v),px+2,y+39);}};
            para(4,x+1);if(readVariable(state,key(7)))para(6,x+8);
        }
    }
    if(draw&&controls&&type!=5){
        const auto button=[&](int x,int y,std::string_view text){Pc98VideoWid::drawGawaFrame(target,{x,y,12,32},true,assets,true);word(text,x+2,y+8);};
        int slot=std::min(count,capacity);
        if(item_.cancelEnabled&&slot<(type==1?16:18)){auto pos=anchor(slot++);button(pos.xBytes+5,pos.yScanline+6,Pc98WIDMULTShopLayout::cancelControlLabel);}
        if(pageCount>1&&slot<(type==1?16:18)){auto pos=anchor(slot);for(int i=0;i<2;++i)button(pos.xBytes+5,pos.yScanline-6+34*i,Pc98WIDMULTShopLayout::pageControlLabels[i]);}
        if(item_.functionEnabled){button(2,160,"\x95\x90\x8a\xed\x8a\x4f\x82\xb7");button(2,194,"\x96\x68\x8b\xef\x8a\x4f\x82\xb7");}
    }
    if (!draw) return;
    target.active=true; target.resource="WIDMULT/WIDSHOW";
    target.sourceScript=state.sourceScript;target.sourceLine=state.sourceLine;
}

void Pc98ScriptSession::restoreWIDMULTBackups(PmBasicAbiState& state, int retainedSlot, bool selectedOnly) {
    // BACK_LOAD/BACK_S_LOAD/BACK_SLCT_LOAD use the live bank, not a one-shot flag.
    constexpr int bank = 0;
    selectedPatternBank_ = bank;
    video_.legacyWritePage().selectedBank = bank;
    writeVariable(state, "PM2_PTBK_BANK", bank);
    const auto count = std::max(0, readVariable(state, "BACK_COUNT"));
    if (selectedOnly) {
        putLiveBackupSlot(state, bank, 0);
    } else {
        for (int slot = 0; slot < count; ++slot)
            if (slot != retainedSlot) putLiveBackupSlot(state, bank, slot);
        if (retainedSlot >= 0 && retainedSlot < count) {
            const auto ax = state.ax, cx = state.cx;
            state.cx = retainedSlot;
            nativeApi_.invoke("C1PATTPD", state);
            state.ax = ax; state.cx = cx;
        }
    }
    writeVariable(state, "PM2_WIDMULT_BACKUP_ACTIVE", 0);
}

void Pc98ScriptSession::drawTextWindowFrame(PmBasicAbiState& state, int type) {
    if (!validTextWindow(type)) return;
    const auto x = readVariable(state, textKey("X", type));
    const auto y = readVariable(state, textKey("Y", type));
    const auto width = readVariable(state, textKey("WIDTH", type));
    const auto height = readVariable(state, textKey("HEIGHT", type));
    auto& page = video_.legacyWritePage();
    std::size_t changed = 0U;
    bool rasterized = false;
    std::string diagnostic;
    if (type >= 16 && type <= 18) {
        // WID_FLAME_SYU_TEXT -> PT_MINI_FRAME(6,BNK_FACE,x,y).
        auto draw = state;
        selectedPatternBank_ = 5;
        page.selectedBank = 5;
        writeVariable(state, "PM2_PTBK_BANK", 5);
        writeVariable(state, "PM2_PICTUER_NUM", 0);
        clearPattern(draw);
        if (loadGeneratedPattern(draw, "SSTEXT2.PT1", true)) {
            draw.ax = x; draw.bx = y; draw.cx = 0;
            blitMaskedPattern(draw, false);
            rasterized = readVariable(state, "PM2_PT_LAST_ERROR") == 0;
        }
        if (!rasterized) diagnostic = readStringVariable(state, "PM2_PT_LAST_ERROR_TEXT");
    } else if (type != 4 && type != 12) {
        // BASE_FLAME -> WID_GAWA_1T -> WID_KAZA2N -> PT_P_KAZARI.
        // The four corners are resident records 69..72, not catalog copies.
        Pc98VideoFrameAssets assets;
        changed = Pc98VideoWid::drawGawaFrame(
            page, Pc98TextWindowRect{x, y, width, height}, false, assets, false);
        rasterized = width > 0 && height > 0;
        auto draw = state;
        selectedPatternBank_ = 15;
        const auto* bank = findPatternBank(15);
        if (!bank && provider_.resources().has("FXKAZA.PT1")) {
            (void)ensureRpgCalendarBank(draw);
            bank = findPatternBank(15);
        }
        if (bank && bank->records.size() == 61 &&
            bank->records[60].fileIndex < bank->resources.size() &&
            bank->resources[bank->records[60].fileIndex] == "FXUNIT.PT1" &&
            provider_.resources().has("FXKAZA.PT1"))
            (void)loadGeneratedPattern(draw, "FXKAZA.PT1", true);
        selectedPatternBank_ = 15;
        page.selectedBank = 15;
        writeVariable(state, "PM2_PTBK_BANK", 15);
        const std::array<int,4> cx{x, x + width - 2, x + width - 2, x};
        const std::array<int,4> cy{y, y, y + height - 5, y + height - 5};
        for (int i=0; i<4; ++i) {
            draw.ax=cx[i]; draw.bx=cy[i]; draw.cx=69+i;
            writeVariable(state, "PM2_PICTUER_NUM", draw.cx);
            blitPattern(draw, false, false, 0);
            if (readVariable(state,"PM2_PT_LAST_ERROR") != 0)
                diagnostic = readStringVariable(state,"PM2_PT_LAST_ERROR_TEXT");
        }
    }
    (void)changed;
    if (rasterized) {
        writeVariable(state, textKey("SOURCE_RASTERIZED", type), 1);
    }
    writeVariable(state, "PM2_TXFRAME_LAST_ERROR", diagnostic.empty() ? 0 : 1);
    writeStringVariable(state, "PM2_TXFRAME_LAST_ERROR_TEXT", diagnostic);
}

void Pc98ScriptSession::drawTextFaceFrame(PmBasicAbiState& state, int type,
                                         int standaloneFrame) {
    writeVariable(state, "PM2_TXFRAME_FACE_RASTERIZED", 0);
    writeVariable(state, "PM2_TXFRAME_FACE_X", 0);
    writeVariable(state, "PM2_TXFRAME_FACE_Y", 0);
    writeVariable(state, "PM2_TXFRAME_FACE_WIDTH", 0);
    writeVariable(state, "PM2_TXFRAME_FACE_HEIGHT", 0);
    writeVariable(state, "PM2_TXFRAME_FACE_FRAME_NUMBER", 0);
    writeVariable(state, "PM2_TXFRAME_FACE_PIXEL_COUNT", 0);
    writeVariable(state, "PM2_TXFRAME_FACE_LAST_ERROR", 0);
    writeStringVariable(state, "PM2_TXFRAME_FACE_RESOURCE", {});
    writeStringVariable(state, "PM2_TXFRAME_FACE_LAST_ERROR_TEXT", {});
    if (!validTextWindow(type) ||
        (standaloneFrame == 0 && readVariable(state, textKey("FACE_BACKUP", type)) == 0)) {
        return;
    }

    // WIDTEXT.ASM WID_TEXT_OPEN selects a face frame by text style after the
    // text frame. WIDFREAM.ASM routes ordinary WIDs to PT_MINI_FRAME(1),
    // guardian-star WID 11 to (2), and tournament WIDs 16..18 to (5).
    // PICTUER.ASM loads FRM01/FRM02 or masked SSFACE in BNK_FACE=5.
    const bool profileWindow = standaloneFrame == 0 && type >= 16 && type <= 18;
    const bool guardianStarWindow = standaloneFrame == 2 ||
        (standaloneFrame == 0 && type == 11);
    const bool maskedFrame = profileWindow;
    const std::string_view frameResource = profileWindow ? "SSFACE.PT1"
        : guardianStarWindow ? "FRM02.PT1" : "FRM01.PT1";
    const auto frameNumber = profileWindow ? 5
        : guardianStarWindow ? 2 : 1;
    const auto faceX = readVariable(state, textKey("FACE_X", type));
    const auto faceY = readVariable(state, textKey("FACE_Y", type));
    const auto frameXOffset = standaloneFrame == 0
        ? faceX - readVariable(state, textKey("FACE_BACKUP_X", type)) : 1;
    const auto frameYOffset = standaloneFrame == 0
        ? faceY - readVariable(state, textKey("FACE_BACKUP_Y", type)) : 8;
    if (faceX < frameXOffset || faceY < frameYOffset) {
        writeVariable(state, "PM2_TXFRAME_FACE_LAST_ERROR", 1);
        writeStringVariable(state, "PM2_TXFRAME_FACE_LAST_ERROR_TEXT",
                            "WIDTEXT face-frame anchor is outside PC-98 VRAM");
        return;
    }

    // PT_MINI_FRAME calls ID_GR_SET_VRM even when the caller previously
    // selected a virtual pattern destination through PIC(11).
    patternDrawTarget_ = false;
    writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
    if (!maskedFrame && state.callOrigin == PmBasicAbiCallOrigin::Source && state.writeStringVariable)
        state.writeStringVariable("__PM2_VALSTR", asm98::decimalBufferWrites(
            static_cast<std::uint16_t>(frameNumber), asm98::DecimalBufferMode::Raw));
    writeVariable(state, "PM2_PICTUER_NUM", 0);
    selectedPatternBank_ = 5; // PICTUER.ASM BNK_FACE.
    video_.legacyWritePage().selectedBank = selectedPatternBank_;
    writeVariable(state, "PM2_PTBK_BANK", selectedPatternBank_);
    writeVariable(state, "PM2_PTMD_MODE", ptmdOverlapMode_);
    writeVariable(state, "PM2_PT_ACTIVE",
                  video_.legacyWritePage().active ? 1 : 0);
    writeStringVariable(state, "PM2_PT_SOURCE_SCRIPT", state.sourceScript);
    writeVariable(state, "PM2_PT_SOURCE_LINE",
                  static_cast<std::int32_t>(state.sourceLine));

    if (!loadGeneratedPattern(state, std::string(frameResource), false)) {
        writeVariable(state, "PM2_TXFRAME_FACE_LAST_ERROR", 1);
        writeStringVariable(
            state, "PM2_TXFRAME_FACE_LAST_ERROR_TEXT",
            "WIDTEXT " + std::string(frameResource) + " load failed: " +
                readStringVariable(state, "PM2_PT_LAST_ERROR_TEXT"));
        return;
    }
    auto draw = state;
    draw.ax = faceX - frameXOffset;
    draw.bx = faceY - frameYOffset;
    draw.cx = 0; // PT_MINI_FRAME puts its frame at pattern record 0.
    if (maskedFrame) blitMaskedPattern(draw, false);
    else blitPattern(draw, false, false, 0);
    if (readVariable(state, "PM2_PT_LAST_ERROR") != 0) {
        writeVariable(state, "PM2_TXFRAME_FACE_LAST_ERROR", 1);
        writeStringVariable(
            state, "PM2_TXFRAME_FACE_LAST_ERROR_TEXT",
            "WIDTEXT " + std::string(frameResource) + " put failed: " +
                readStringVariable(state, "PM2_PT_LAST_ERROR_TEXT"));
        return;
    }

    writeVariable(state, "PM2_TXFRAME_FACE_RASTERIZED", 1);
    writeVariable(state, "PM2_TXFRAME_FACE_X", readVariable(state, "PM2_PT_X"));
    writeVariable(state, "PM2_TXFRAME_FACE_Y", readVariable(state, "PM2_PT_Y"));
    writeVariable(state, "PM2_TXFRAME_FACE_WIDTH",
                  readVariable(state, "PM2_PT_WIDTH"));
    writeVariable(state, "PM2_TXFRAME_FACE_HEIGHT",
                  readVariable(state, "PM2_PT_HEIGHT"));
    writeVariable(state, "PM2_TXFRAME_FACE_PIXEL_COUNT",
                  readVariable(state, "PM2_PT_PIXEL_COUNT"));
    writeVariable(state, "PM2_TXFRAME_FACE_FRAME_NUMBER", frameNumber);
    writeStringVariable(state, "PM2_TXFRAME_FACE_RESOURCE",
                        std::string(frameResource));
}

void Pc98ScriptSession::rasterizeTextLine(PmBasicAbiState& state, int type,
                                           std::string_view line, bool advanceLine) {
    if (!validTextWindow(type)) return;
    const auto cursorX = readVariable(state, textKey("TEXT_X", type));
    const auto cursorY = readVariable(state, textKey("TEXT_Y", type));
    const auto baseX = readVariable(state, textKey("SCROLL_BASE_X", type));
    const auto baseY = readVariable(state, textKey("SCROLL_BASE_Y", type));
    const auto width = type == 4 ? 78 : std::max(
        1, readVariable(state, textKey("WIDTH", type)) -
               (type == 12 ? 0 : type >= 16 && type <= 18 ? 6 : 2));
    const auto height = type == 4 ? 66 : std::max(
        1, readVariable(state, textKey("HEIGHT", type)) -
               (type >= 16 && type <= 18 ? 22 : 16));
    const auto lineStep = std::max(1, readVariable(state, textKey("LINE_STEP", type)));
    const Pc98ByteRect clip{
        Pc98ByteX{static_cast<std::uint32_t>(std::max(0, baseX))},
        static_cast<std::uint32_t>(std::max(0, baseY)),
        static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    const auto raster = Pc98VideoWid::rasterizeVtxText(
        video_.legacyWritePage(), pc98GlyphAtlas_.get(), line, clip,
        cursorX, cursorY,
        std::clamp(readVariable(state, "PM2_TX_GLYPH_SIZE"), 0, 3),
        static_cast<std::uint8_t>(std::clamp(
            readVariable(state, textKey("GLYPH_COLOR", type)), 0, 15)),
        lineStep,
        std::clamp(readVariable(state, textKey("BACKGROUND_STYLE", type)), 0, 2),
        false, true, true, baseX, advanceLine,
        readVariable(state, textKey("COLUMNS", type)),
        readVariable(state, textKey("ROWS", type)));
    writeVariable(state, "PM2_TXTEXT_LAST_ERROR", raster.success ? 0 : 1);
    writeStringVariable(state, "PM2_TXTEXT_LAST_ERROR_TEXT", raster.diagnostic);
    if (!raster.success) return;
    writeVariable(state, textKey("TEXT_X", type), advanceLine ? baseX : raster.cursorXBytes);
    writeVariable(state, textKey("TEXT_Y", type), raster.cursorY);
    writeVariable(state, textKey("SOURCE_RASTERIZED", type), 1);
}


} // namespace pm2
