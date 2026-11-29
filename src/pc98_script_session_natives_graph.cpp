#include "pc98_script_session_shared.hpp"

namespace pm2 {

void Pc98ScriptSession::registerNativesGraph() {
    constexpr int handleCapacity = 5; // WIDGRAP HANDLE_DIM
    // Host presentation slots for entries that do not use a script handle.
    constexpr int untrackedGraph = 27;
    constexpr int statusGraph = 28;
    constexpr int profileGraph = 29;
    constexpr int longNameGraph = 30;
    constexpr int iconGraph = 31;
    const auto clampGraphHandle = [this](const PmBasicAbiState& state, int requested) {
        const auto limit = runtime_.numericVariables().contains("PM2_WIDGRAP_HDL_DIM")
            ? static_cast<std::uint16_t>(readVariable(state, "PM2_WIDGRAP_HDL_DIM"))
            : static_cast<std::uint16_t>(handleCapacity);
        const int handle = std::min(static_cast<std::uint16_t>(requested), limit);
        if (handle > handleCapacity)
            throw Error("WIDGRAP handle exceeds the resident table");
        return handle;
    };
    const auto assignGraphHandle = [this, clampGraphHandle](PmBasicAbiState& state,
                                                           int requested, int type) {
        const int handle = clampGraphHandle(state, requested);
        writeVariable(state, "PM2_WIDGRAP_HANDLE", handle);
        writeVariable(state, "PM2_WIDGRAP_TYPE", type);
        if (handle != 0) {
            // HANDLE_ASSIGN saves the caller's IGRP_CNT. STATUS draws seven
            // rows independently of the count saved here.
            writeVariable(state, graphKey("HDL_ASSIGNED", handle), 1);
            writeVariable(state, graphKey("HDL_TYPE", handle), type);
            writeVariable(state, graphKey("HDL_X", handle), readVariable(state, "IGRP_X"));
            writeVariable(state, graphKey("HDL_Y", handle), readVariable(state, "IGRP_Y"));
            writeVariable(state, graphKey("HDL_COUNT", handle), readVariable(state, "IGRP_CNT"));
            writeVariable(state, "PM2_WIDGRAP_UPDATE_HANDLE", handle);
        }
        return handle;
    };
    const auto clearGraphWids = [this](PmBasicAbiState& state) {
        for (std::int32_t handle = 1; handle <= 32; ++handle) {
            writeVariable(state, graphKey("ACTIVE", handle), 0);
            writeVariable(state, graphKey("COUNT", handle), 0);
            writeVariable(state, graphKey("SOURCE_RASTERIZED", handle), 0);
        }
        writeVariable(state, "PM2_GR_NAME_ACTIVE", 0);
        writeVariable(state, "PM2_GR_NAME_SOURCE_RASTERIZED", 0);
        writeStringVariable(state, "PM2_GR_NAME", {});
        writeVariable(state, "PM2_GR_NAME_COUNT", 0);
    };
    const auto drawGraphField = [this](PmBasicAbiState& state,
                                      std::string_view text, int xBytes,
                                      int y, int widthBytes) {
        if (text.empty()) return true;
        if (xBytes < 0 || xBytes >= 80 || y < 0 || y >= 400 ||
            widthBytes <= 0) return false;
        const Pc98ByteRect clip{
            Pc98ByteX{static_cast<std::uint32_t>(xBytes)},
            static_cast<std::uint32_t>(y),
            static_cast<std::uint32_t>(std::min(widthBytes, 80 - xBytes)),
            static_cast<std::uint32_t>(std::min(16, 400 - y))};
        const auto raster = Pc98VideoWid::rasterizeVtxText(
            video_.legacyWritePage(), pc98GlyphAtlas_.get(), text, clip,
            xBytes, y, 0, 15, 16, 1, false, true, false);
        if (raster.success) {
            video_.legacyWritePage().sourceScript = state.sourceScript;
            video_.legacyWritePage().sourceLine = state.sourceLine;
        }
        return raster.success;
    };
    const auto rasterizeGraphRecordText = [this](
        PmBasicAbiState& state, int handle, int row, int kind,
        int originX, int originY, int rawValue) {
        // WIDONEGRP calls PARA_UP_CUT before both the bar and number.
        // Keep PARA_NOW raw; only the displayed value is saturated.
        const auto numericValue = kind == 1 ? std::clamp(rawValue, 0, 999) : rawValue;
        if (state.callOrigin == PmBasicAbiCallOrigin::Source && state.writeStringVariable) {
            const auto word = static_cast<std::uint16_t>(numericValue);
            using Mode = asm98::DecimalBufferMode;
            if (kind == 1)
                state.writeStringVariable("__PM2_VALSTR", asm98::decimalBufferWrites(word, Mode::Spaced));
            if (kind == 8 && row < 3) {
                const auto bytes = asm98::statusDecimalBufferWrites(word, row < 2);
                state.writeStringVariable("__PM2_VALSTR", bytes);
                state.writeStringVariable("__PM2_STR_BUFF", asm98::statusFullWidth(bytes, row < 2));
            }
            if (kind == 7) {
                state.writeStringVariable("__PM2_VALSTR", asm98::decimalBufferWrites(word, Mode::Raw));
                auto text = std::string(asm98::decstr(word).data());
                for (std::size_t i=0; i<2 && text[i]=='0'; ++i) text[i]=' ';
                text.insert(3, 1, '.');
                state.writeStringVariable("__PM2_STR_VAL_BUFF", text);
            }
        }
        const int rowY = originY +
            Pc98ProfileStatusLayout::graphTopInsetScanlines +
            Pc98ProfileStatusLayout::graphRowHeightScanlines * row;
        using Layout = Pc98ProfileStatusLayout;
        if (kind == 6 || kind == 8 || kind == 9 || kind == 10) {
            const auto label = readStringVariable(
                state, graphKey("LABEL", handle, row));
            const auto field = [&](std::string_view text, int x, int y,
                                   int width, int color = 15) {
                if (text.empty() || x < 0 || x >= 80 || y < 0 || y >= 400 ||
                    width <= 0) return;
                const Pc98ByteRect clip{Pc98ByteX{static_cast<unsigned>(x)},
                    static_cast<unsigned>(y), static_cast<unsigned>(std::min(width, 80-x)),
                    static_cast<unsigned>(std::min(16, 400-y))};
                (void)Pc98VideoWid::rasterizeVtxText(
                    video_.legacyWritePage(), pc98GlyphAtlas_.get(), text, clip,
                    x, y, 0, color, 16, 1, false, true, false);
            };
            auto value = readStringVariable(state, graphKey("VALUE_TEXT", handle, row));
            if (kind == 8) {
                const int x = originX + Layout::statusLeftInsetBytes;
                const int y = originY + Layout::statusTopInsetScanlines +
                              row * Layout::statusRowHeightScanlines;
                const int offset = row < 2 ? Layout::statusPercentValueOffsetBytes :
                                             Layout::statusNumericValueOffsetBytes;
                field(label, x, y, row < 3 ? offset : Layout::statusFrameWidthBytes-2,
                      row >= 3 && numericValue == 0 ? Layout::statusFlagOffColorIndex :
                                                      Layout::statusTextColorIndex);
                if (row < 3) {
                    if (state.callOrigin == PmBasicAbiCallOrigin::Source) {
                        const auto bytes = asm98::statusDecimalBufferWrites(
                            static_cast<std::uint16_t>(numericValue), row < 2);
                        value = asm98::statusFullWidth(bytes, row < 2);
                    } else {
                        if (value.empty()) value = std::to_string(numericValue);
                        if (row < 2) value += '%';
                    }
                    field(value, x + offset, y, Layout::statusFrameWidthBytes-offset-2,
                          Layout::statusTextColorIndex);
                }
            } else if (kind == 10) {
                const int x = originX + Layout::iconLeftInsetBytes;
                const int y = originY + Layout::iconTopInsetScanlines +
                              row * Layout::iconRowHeightScanlines;
                const int offset = Layout::iconNameOffsetBytes;
                field(readStringVariable(state, graphKey("ITEM_TEXT", handle, row)),
                      x, y, Layout::iconRasterOffsetBytes);
                field(label, x + offset, y, Layout::iconFrameWidthBytes-offset-2);
                field(value, x + offset, y + Layout::iconHelpOffsetScanlines,
                      Layout::iconFrameWidthBytes-offset-2);
            } else {
                const int x = originX + Layout::profileLeftInsetBytes;
                const int y = originY + Layout::profileTopInsetScanlines +
                              row * Layout::profileRowHeightScanlines;
                const int offset = kind == 6 ? Layout::profileValueOffsetBytes :
                                              Layout::longNameValueOffsetBytes;
                if (kind == 9) {
                    // WID_FRAME_LONGN prints DECSTR/STRZTS from BUFFER.
                    value = asm98::decimalBufferWrites(
                        static_cast<std::uint16_t>(numericValue),
                        asm98::DecimalBufferMode::Spaced);
                    if (state.callOrigin == PmBasicAbiCallOrigin::Source &&
                        state.writeStringVariable)
                        state.writeStringVariable("__PM2_VALSTR", value);
                    value.pop_back(); // DECSTR's NUL is for the guest buffer.
                    writeStringVariable(state, graphKey("VALUE_TEXT", handle, row), value);
                }
                field(label, x, y, offset);
                field(value, x + offset, y, Layout::profileFrameWidthBytes-offset-2);
            }
            return true;
        }
        if (kind == 7) {
            const int labelX = originX + Layout::graphLeftInsetBytes;
            const int firstX = (labelX + Layout::proportionValueOffsetBytes) * 8;
            constexpr int fieldWidth = 6 * 8;
            auto& page = video_.legacyWritePage();
            if (firstX < 0 || firstX > page.width - fieldWidth ||
                rowY < 0 || rowY > page.height - Layout::graphRowHeightScanlines)
                return false;
            const auto value = fixedTwoDecimal(static_cast<std::uint16_t>(numericValue));
            for (int dy = 0; dy < Layout::graphRowHeightScanlines; ++dy) {
                const auto offset = static_cast<std::size_t>(rowY + dy) * page.width + firstX;
                std::fill_n(page.indexedPixels.begin() + offset, fieldWidth, 0U);
                std::fill_n(page.alpha.begin() + offset, fieldWidth, 255U);
            }
            const int pad = std::max(0, 6 - static_cast<int>(value.size()));
            for (std::size_t i = 0; i < value.size() && i + pad < 6U; ++i) {
                const char ch = value[i];
                const auto glyph = pc98MiniDigitRows(ch, true);
                for (int dy = 0; dy < 12; ++dy) {
                    const unsigned bits = ch == '.' ? (dy >= 10 ? 0x18U : 0U)
                                                    : glyph[dy];
                    for (int dx = 0; dx < 8; ++dx)
                        if (bits & (0x80U >> dx))
                            page.indexedPixels[static_cast<std::size_t>(rowY+1+dy)*page.width +
                                               firstX + (i+pad)*8 + dx] = 15;
                }
            }
            if (handle != 0)
                writeVariable(state, graphKey("VALUE_SOURCE_RASTERIZED", handle, row), 1);
            return true;
        }
        if (kind != 1) return false;
        const auto labelX = originX +
            Pc98ProfileStatusLayout::graphLeftInsetBytes;
        const auto valueX = labelX +
            Pc98ProfileStatusLayout::genericValueOffsetBytes;
        // WID_FRAME_G_PPARA uses DECSTR -> STRZTS -> MGXPRN (8x12),
        // separately from the initial name drawn with VTXPOR.
        bool valueDrawn = false;
        {
            auto& page = video_.legacyWritePage();
            const int firstX = valueX * 8;
            const int firstY = rowY + 1; // WID_FRAME_G_PPARA INC BX
            constexpr int valueWidth = 3 * 8; // GRP_VALUE_XL
            constexpr int valueHeight = 14;
            if (firstX >= 0 && firstX <= page.width - valueWidth &&
                rowY >= 0 && rowY <= page.height - valueHeight &&
                page.indexedPixels.size() ==
                    static_cast<std::size_t>(page.width) * page.height &&
                page.alpha.size() == page.indexedPixels.size()) {
                // BOXPAL(W_COL9) clears the three-byte value field before
                // printing a new number; do not erase the adjacent bar area.
                for (int dy = 0; dy < valueHeight; ++dy)
                    for (int dx = 0; dx < valueWidth; ++dx) {
                        const auto at = static_cast<std::size_t>(rowY + dy) *
                                            page.width + firstX + dx;
                        page.indexedPixels[at] = 0U; // W_COL9
                        page.alpha[at] = 255U;
                    }
                const auto digits = std::to_string(numericValue);
                const int pad = 3 - static_cast<int>(digits.size());
                for (int i = 0; i < static_cast<int>(digits.size()); ++i) {
                    const auto rows = pc98MiniDigitRows(
                        digits[static_cast<std::size_t>(i)], true);
                    const int glyphX = firstX + (pad + i) * 8;
                    for (int dy = 0; dy < 12; ++dy) {
                        const auto bits = rows[static_cast<std::size_t>(dy)];
                        for (int dx = 0; dx < 8; ++dx) {
                            if ((bits & (0x80U >> dx)) == 0U) continue;
                            const auto at = static_cast<std::size_t>(firstY + dy) *
                                                page.width + glyphX + dx;
                            page.indexedPixels[at] = 15U; // GRP_TXTCOLOR2
                            page.alpha[at] = 255U;
                        }
                    }
                }
                page.active = true;
                page.sourceScript = state.sourceScript;
                page.sourceLine = state.sourceLine;
                valueDrawn = true;
            }
        }
        if (handle != 0)
            writeVariable(state, graphKey("VALUE_SOURCE_RASTERIZED", handle, row),
                          valueDrawn ? 1 : 0);
        return valueDrawn;
    };
    // WIDGRAP::VRAM_ASSIGN -> PT_VRAM_ID_ALL_ASSIGN. GR_F(1) does
    // not enter this routine; only the drawing selectors do.
    const auto assignGraphVram = [this](PmBasicAbiState& state) {
        patternDrawTarget_ = false;
        writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
        writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
    };
    // BASE_FLAME -> WID_GAWA_1T -> WID_KAZA2N -> PT_FRM_KAZARI.
    // Use live calendar bank records rather than independent decoded corners.
    const auto drawGraphBaseFrame = [this](PmBasicAbiState& state,
                                          int x, int y, int width, int height) {
        auto& page = video_.legacyWritePage();
        const auto painted = Pc98VideoWid::drawGawaFrame(
            page, {x, y, width, height}, false, {}, false);
        auto draw = state;
        patternDrawTarget_ = false;
        writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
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
        const std::array<int,4> cx{x,x+width-2,x+width-2,x};
        const std::array<int,4> cy{y,y,y+height-5,y+height-5};
        for (int i=0; i<4; ++i) {
            draw.ax=cx[i]; draw.bx=cy[i]; draw.cx=69+i;
            writeVariable(state,"PM2_PICTUER_NUM",draw.cx);
            blitPattern(draw,false,false,0);
        }
        return painted;
    };
    const auto captureGraphFrame = [this](PmBasicAbiState& state,
                                           int xBytes, int y,
                                           int widthBytes, int height) {
        if (readVariable(state, "PM2_GR_BACKUP_ACTIVE") == 0) return;
        const int bank = readVariable(state, "PM2_GR_BACKUP_BANK");
        int slot = -1;
        if (!captureWindowBankRect(state, bank, xBytes, y, widthBytes, height, slot))
            throw Error("WIDGRAP C1PATGTA failed");
        writeVariable(state, "PM2_GR_BACKUP_COUNT", readVariable(state, "PM2_GR_BACKUP_COUNT") + 1);
        selectedPatternBank_ = 0;
        video_.legacyWritePage().selectedBank = 0;
        writeVariable(state, "PM2_PTBK_BANK", 0);
    };
    // WID_GOLD_OPEN and WID_FRAME_GOLD_GOLD share the amount rectangle.
    constexpr int goldWidthBytes = 20;
    constexpr int goldRowHeight = 19;
    constexpr int goldTop = 9;
    const auto drawGoldAmount = [this](PmBasicAbiState& state, int xBytes,
                                       int y, int value) {
        auto& page = video_.legacyWritePage();
        const auto bankBefore = selectedPatternBank_;
        const auto virtualBefore = patternDrawTarget_;
        auto scratch = state;
        const bool ready = ensureRpgCalendarBank(scratch);
        if (ready) {
            (void)Pc98VideoWid::clearText(page,
                {Pc98ByteX{static_cast<unsigned>(xBytes)},
                 static_cast<unsigned>(y), 7, 16}, 1);
            patternDrawTarget_ = false;
            const auto digits = std::to_string(static_cast<std::uint16_t>(value));
            const int start = xBytes + 5 - static_cast<int>(digits.size());
            const auto put = [&](int x, int record) {
                scratch.ax = x;
                scratch.bx = y;
                scratch.cx = record;
                writeVariable(state,"PM2_PICTUER_NUM",record);
                blitPattern(scratch, false, false, 0);
            };
            // PT_GRP_GOLD uses five FXNUM positions and FXUNIT record 60.
            for (std::size_t i = 0; i < digits.size(); ++i)
                put(start + static_cast<int>(i), 30 + digits[i] - '0');
            put(xBytes + 5, 60);
        }
        patternDrawTarget_ = virtualBefore;
        selectedPatternBank_ = bankBefore;
        page.selectedBank = bankBefore;
        writeVariable(state, "PM2_PTBK_BANK", bankBefore);
    };
    const auto snapshotGraph = [this, captureGraphFrame, drawGraphField, drawGoldAmount,
                                assignGraphVram, drawGraphBaseFrame,
                                rasterizeGraphRecordText](
                                      PmBasicAbiState& state,
                                      std::int32_t kind,
                                      std::int32_t windowType,
                                      std::int32_t handle,
                                      std::int32_t fixedCount = -1,
                                      bool drawOuterFrame = true) {
        assignGraphVram(state);
        if (handle < 1 || handle > 32) {
            throw Error("graph handle is outside 1..32");
        }
        auto count = fixedCount >= 0 ? fixedCount : readVariable(state, "IGRP_CNT");
        if (count < 0 || count > 64) {
            throw Error("graph record count is outside 0..64");
        }
        writeVariable(state, graphKey("ACTIVE", handle), 1);
        writeVariable(state, graphKey("KIND", handle), kind);
        writeVariable(state, graphKey("TYPE", handle), windowType);
        writeVariable(state, graphKey("COUNT", handle), count);
        writeVariable(state, graphKey("X", handle), readVariable(state, "IGRP_X"));
        writeVariable(state, graphKey("Y", handle), readVariable(state, "IGRP_Y"));
        writeVariable(state, graphKey("SOURCE_RASTERIZED", handle), 0);
        writeVariable(state, graphKey("FRAME_SOURCE_RASTERIZED", handle), 0);
        // WIDGRAP window owners capture the complete rectangle before
        // painting. GR_CLOSE consumes these records in reverse order.
        using Layout = Pc98ProfileStatusLayout;
        const int x = readVariable(state, graphKey("X", handle));
        const int y = readVariable(state, graphKey("Y", handle));
        int width = 0;
        int height = 0;
        if (kind == 1 || kind == 7) {
            width = Layout::proportionFrameWidthBytes;
            height = Layout::proportionTopBottomScanlines +
                     count * Layout::graphRowHeightScanlines;
        } else if (kind == 6 || kind == 9) {
            width = Layout::profileFrameWidthBytes;
            height = Layout::profileFrameBottomExtraScanlines +
                     count * Layout::profileRowHeightScanlines;
        } else if (kind == 8) {
            width = Layout::statusFrameWidthBytes;
            height = Layout::statusFrameHeightScanlines;
        } else if (kind == 11) {
            width = goldWidthBytes;
            height = goldTop + count * goldRowHeight + 7;
        } else if (kind == 10) {
            width = Layout::iconFrameWidthBytes;
            height = 16 + count * Layout::iconRowHeightScanlines;
        }
        if (drawOuterFrame && width > 0) {
            captureGraphFrame(state, x, y, width, height);
            auto& page = video_.legacyWritePage();
            std::size_t painted = 0;
            if (kind == 1 || kind == 7) {
                if (windowType >= 1 && windowType <= 5)
                    painted = drawGraphBaseFrame(state, x, y, width, height);
            } else if (kind == 11) {
                painted = Pc98VideoWid::drawGawaFrame(
                    page, {x, y, width, height}, false, {}, false, {0, 14, 3, 4});
            } else {
                painted = drawGraphBaseFrame(state, x, y, width, height);
            }
            writeVariable(state, graphKey("FRAME_SOURCE_RASTERIZED", handle),
                          painted != 0 ? 1 : 0);
        }
        for (std::int32_t record = 0; record < count; ++record) {
            const auto index = static_cast<std::size_t>(record);
            writeStringVariable(state, graphKey("LABEL", handle, record),
                                readStringVariable(state, indexedName("IGRP_TBL1", index)));
            writeVariable(state, graphKey("STYLE", handle, record),
                          readVariable(state, indexedName("IGRP_TBL2", index)));
            writeVariable(state,
                          graphKey("ICON_SOURCE_RASTERIZED", handle, record), 0);
            writeVariable(state,
                          graphKey("TEXT_SOURCE_RASTERIZED", handle, record), 0);
            writeVariable(state,
                          graphKey("VALUE_SOURCE_RASTERIZED", handle, record), 0);
            writeVariable(state, graphKey("VALUE", handle, record),
                          readVariable(state, indexedName("IGRP_TBL3", index)));
            writeStringVariable(state, graphKey("VALUE_TEXT", handle, record),
                kind == 9 ? std::string{} :
                            readStringVariable(state, indexedName("IGRP_TBL3", index)));
            writeStringVariable(state, graphKey("ITEM_TEXT", handle, record),
                                readStringVariable(state, indexedName("IGRP_TBL4", index)));
            if (kind == 11 && x >= 0 && x <= 80 - goldWidthBytes &&
                y >= 0 && y <= 400 - height) {
                auto& page = video_.legacyWritePage();
                const int rowX = x + 2;
                const int rowY = y + goldTop + record * goldRowHeight;
                // WID_FLAME_GOLDONE paints the name backing and a rule
                // beneath the 7-byte amount field.
                const auto fill = [&](int column, int top, int bytes,
                                      int lines, std::uint8_t color) {
                    for (int dy = 0; dy < lines; ++dy) {
                        const auto at = static_cast<std::size_t>(top + dy) *
                                        page.width + column * 8;
                        std::fill_n(page.indexedPixels.begin() + at, bytes * 8, color);
                        std::fill_n(page.alpha.begin() + at, bytes * 8, 255U);
                    }
                };
                fill(rowX, rowY - 1, 16, 18, 5);
                fill(rowX + 8, rowY + 16, 7, 1, 4);
                const auto label = readStringVariable(
                    state, graphKey("LABEL", handle, record));
                (void)drawGraphField(state, label, rowX, rowY, 8);
                drawGoldAmount(state, rowX + 8, rowY,
                    readVariable(state, graphKey("VALUE", handle, record)));
                continue;
            }
            if (kind == 1 || kind == 7) {
                const auto x = readVariable(state, graphKey("X", handle));
                const auto y = readVariable(state, graphKey("Y", handle));
                // The no-frame entry still paints each generic row.
                if (windowType >= 1 && windowType <= 5 &&
                    (kind == 1 || drawOuterFrame)) {
                    (void)Pc98VideoGraph::rasterizeGenericRowBackground(
                        video_.legacyWritePage(), windowType, x, y, record);
                }
                const auto label = readStringVariable(
                    state, graphKey("LABEL", handle, record));
                const auto rowY = y + Layout::graphTopInsetScanlines +
                    record * Layout::graphRowHeightScanlines;
                const auto labelWidth = kind == 1 ? Layout::genericValueOffsetBytes
                                                  : Layout::proportionValueOffsetBytes;
                // WIDONEGRP and WIDONEPROPR both draw the name before the bar.
                const bool labelDrawn = label.empty() ||
                    ((kind == 7 || pc98GlyphAtlas_ != nullptr) &&
                     drawGraphField(state, label, x + Layout::graphLeftInsetBytes,
                                    rowY, labelWidth));
                const auto rawValue = readVariable(state, graphKey("VALUE", handle, record));
                const auto drawn = Pc98VideoGraph::rasterizeRecordBar(
                    video_.legacyWritePage(), kind, x, y, record,
                    kind == 1 ? std::clamp(rawValue, 0, 999)
                              : static_cast<std::uint16_t>(rawValue),
                    state.sourceScript, state.sourceLine);
                if (drawn > 0U) {
                    writeVariable(state,
                                  graphKey("SOURCE_RASTERIZED", handle), 1);
                }
                const bool textDrawn =
                    rasterizeGraphRecordText(state, handle, record, kind, x, y, rawValue);
                if (kind == 1) {
                    // WID_PR_OPEN_VAL writes PARA_NOW after each row.
                    const auto updateHandle = readVariable(state, "PM2_WIDGRAP_UPDATE_HANDLE");
                    if (updateHandle != 0 && record < 8)
                        writeVariable(state, graphKey("PARA_NOW", updateHandle, record), rawValue);
                }
                writeVariable(state, graphKey("TEXT_SOURCE_RASTERIZED", handle, record),
                              labelDrawn && (kind == 7 || textDrawn) ? 1 : 0);
                if (kind == 1) {
                    // WIDONEGRP ends every initial record with
                    // WID_FLAME_GRP_OFF -> FLAME_GRP_ONOFF (color 7).
                    (void)Pc98VideoGraph::rasterizeGenericRecordLamp(
                        video_.legacyWritePage(), x, y, record,
                        Pc98ProfileStatusLayout::genericLampOffColorIndex,
                        state.sourceScript, state.sourceLine);
                }
            } else {
                (void)rasterizeGraphRecordText(
                    state, handle, record, kind, x, y,
                    readVariable(state, graphKey("VALUE", handle, record)));
            }
        }
    };
    const auto updateGraph = [this, clampGraphHandle, drawGoldAmount, assignGraphVram,
                              rasterizeGraphRecordText](
                                 PmBasicAbiState& state, int kind) {
        assignGraphVram(state);
        const int handle = clampGraphHandle(state, state.ax);
        const int row = static_cast<std::uint16_t>(state.bx);
        if (row >= 64) throw Error("graph update record exceeds the drawing range");

        writeVariable(state, "PM2_WIDGRAP_HANDLE", handle);
        if (handle != 0) {
            writeVariable(state, "PM2_WIDGRAP_TYPE",
                          readVariable(state, graphKey("HDL_TYPE", handle)));
            writeVariable(state, "IGRP_X",
                          readVariable(state, graphKey("HDL_X", handle)));
            writeVariable(state, "IGRP_Y",
                          readVariable(state, graphKey("HDL_Y", handle)));
            writeVariable(state, "IGRP_CNT",
                          readVariable(state, graphKey("HDL_COUNT", handle)));
            writeVariable(state, "PM2_WIDGRAP_UPDATE_HANDLE", handle);
        }
        const int x = readVariable(state, "IGRP_X");
        const int y = readVariable(state, "IGRP_Y");
        const bool trackPresentation = handle != 0 &&
            readVariable(state, graphKey("ACTIVE", handle)) != 0 &&
            readVariable(state, graphKey("KIND", handle)) == kind &&
            readVariable(state, graphKey("X", handle)) == x &&
            readVariable(state, graphKey("Y", handle)) == y &&
            row < readVariable(state, graphKey("COUNT", handle));
        const auto updateHandle = readVariable(state, "PM2_WIDGRAP_UPDATE_HANDLE");
        const bool trackedParameter = kind == 1 && updateHandle != 0 && row < 8;
        const auto parameter = trackedParameter ? graphKey("PARA_NOW", updateHandle, row)
                                                : std::string{};
        const auto previousValue = trackedParameter &&
                                   runtime_.numericVariables().contains(parameter)
            ? readVariable(state, parameter)
            : trackPresentation ? readVariable(state, graphKey("VALUE", handle, row)) : 0;
        if (trackedParameter) writeVariable(state, parameter, state.cx);
        writeVariable(state, "PM2_GRAPH_UPDATE_KIND", kind);
        writeVariable(state, "PM2_GRAPH_UPDATE_HANDLE", handle);
        writeVariable(state, "PM2_GRAPH_UPDATE_RECORD", row);
        writeVariable(state, "PM2_GRAPH_UPDATE_VALUE", state.cx);
        if (trackPresentation) {
            writeVariable(state, graphKey("VALUE", handle, row), state.cx);
            writeStringVariable(state, graphKey("VALUE_TEXT", handle, row), {});
        }
        if (kind == 11) {
            const int rowY = y + goldTop + row * goldRowHeight;
            if (x >= 0 && x <= 80 - goldWidthBytes &&
                y >= 0 && rowY <= 400 - 16) {
                drawGoldAmount(state, x + 10, rowY, state.cx);
            }
            return;
        }
        if (kind == 1 && previousValue == state.cx) {
            // WIDONEGRP_UPD takes only the OFF-lamp path when PARA_NOW is
            // unchanged; it does not repaint the bar or the MGX value field.
            const auto pixels = Pc98VideoGraph::rasterizeGenericRecordLamp(
                video_.legacyWritePage(), x, y, row,
                Pc98ProfileStatusLayout::genericLampOffColorIndex,
                state.sourceScript, state.sourceLine);
            writeVariable(state, "PM2_GRAPH_SOURCE_PIXELS",
                          static_cast<std::int32_t>(std::min<std::size_t>(
                              pixels, static_cast<std::size_t>(
                                  std::numeric_limits<std::int32_t>::max()))));
            if (trackPresentation)
                writeVariable(state, graphKey("SOURCE_RASTERIZED", handle), 1);
            return;
        }
        // Both source updates paint directly on the live write page.
        // WIDONEPROPR_UPD draws the bar and then the number.
        const auto drawn = Pc98VideoGraph::rasterizeRecordBar(
            video_.legacyWritePage(), kind, x, y, row,
            kind == 1 ? std::clamp(state.cx, 0, 999)
                      : static_cast<std::uint16_t>(state.cx),
            state.sourceScript, state.sourceLine);
        writeVariable(state, "PM2_GRAPH_SOURCE_PIXELS",
                      static_cast<std::int32_t>(std::min<std::size_t>(
                          drawn, static_cast<std::size_t>(
                                     std::numeric_limits<std::int32_t>::max()))));
        if (trackPresentation)
            writeVariable(state, graphKey("SOURCE_RASTERIZED", handle), 1);
        (void)rasterizeGraphRecordText(
            state, trackPresentation ? handle : 0, row, kind, x, y, state.cx);
        if (kind == 1) {
            const auto color = state.cx > previousValue
                ? Pc98ProfileStatusLayout::genericLampUpColorIndex
                : Pc98ProfileStatusLayout::genericLampDownColorIndex;
            (void)Pc98VideoGraph::rasterizeGenericRecordLamp(
                video_.legacyWritePage(), x, y, row, color,
                state.sourceScript, state.sourceLine);
        }
    };
    const auto blitGraphFace = [this, captureGraphFrame](PmBasicAbiState& caller,
                                      const std::string& name,
                                      std::int32_t frameXBytes,
                                      std::int32_t frameY) {
        // GR_F_02F/04F use CPU scratch registers, not REG_TABLE outputs.
        // The copied state retains DATA callbacks and resource/bank effects,
        // while internal frame coordinates never escape to PM-BASIC.
        // All loads below are synchronous HostGenerated pattern operations.
        auto state = caller;
        // KOSO4/WIDGRAP.ASM SETING_FACE -> FACE_FRAME saves the complete
        // 14-byte x 120-scanline frame rectangle before PT_MINI_FRAME(1).
        // WIDFACE/WIDFACEGIRL then place the portrait one byte and eight
        // scanlines inside that frame.
        constexpr int kFaceFrameWidthBytes = 14; // FACESIZEX
        constexpr int kFaceFrameHeight = 120;    // FACESIZEY
        constexpr int kFaceImageXOffsetBytes = 1;
        constexpr int kFaceImageYOffsetScanlines = 8;
        captureGraphFrame(state, frameXBytes, frameY,
                          kFaceFrameWidthBytes, kFaceFrameHeight);

        selectedPatternBank_ = 5; // PICTUER.ASM BNK_FACE.
        video_.legacyWritePage().selectedBank = selectedPatternBank_;
        writeVariable(state, "PM2_PTBK_BANK", selectedPatternBank_);
        writeVariable(state, "PM2_PTMD_MODE", ptmdOverlapMode_);
        writeVariable(state, "PM2_PT_ACTIVE",
                      video_.legacyWritePage().active ? 1 : 0);
        writeStringVariable(state, "PM2_PT_SOURCE_SCRIPT", state.sourceScript);
        writeVariable(state, "PM2_PT_SOURCE_LINE",
                      static_cast<std::int32_t>(state.sourceLine));
        writeVariable(state, "PM2_GR_FACE_FRAME_RASTERIZED", 0);
        writeStringVariable(state, "PM2_GR_FACE_FRAME_RESOURCE", "FRM01.PT1");

        if (state.callOrigin == PmBasicAbiCallOrigin::Source && state.writeStringVariable)
            state.writeStringVariable("__PM2_VALSTR", asm98::decimalBufferWrites(
                1, asm98::DecimalBufferMode::Raw));
        writeVariable(state, "PM2_PICTUER_NUM", 0);
        clearPattern(state);
        if (loadGeneratedPattern(state, "FRM01.PT1", true)) {
            state.ax = frameXBytes;
            state.bx = frameY;
            state.cx = 0; // PT_MINI_FRAME draws record 0 at WID_XFB/WID_YFB.
            writeVariable(state,"PM2_PICTUER_NUM",0);
            blitPattern(state, false, false, 0);
            if (readVariable(state, "PM2_PT_LAST_ERROR") == 0) {
                writeVariable(state, "PM2_GR_FACE_FRAME_RASTERIZED", 1);
            }
        }

        const auto destinationXBytes = frameXBytes + kFaceImageXOffsetBytes;
        const auto destinationY = frameY + kFaceImageYOffsetScanlines;
        const auto resource = resolvePatternFilename(name);
        // PT_FACE selects the bank again and clears the frame records before
        // loading the face, even when that load fails.
        clearPattern(state);
        writeVariable(state, "PM2_PICTUER_NUM", 0);
        try {
            if (resource.empty() || !loadGeneratedPattern(state, resource, true))
                throw Error("graph face PT1 load failed: " + resource + ": " +
                            readStringVariable(state, "PM2_PT_LAST_ERROR_TEXT"));
            state.ax = destinationXBytes;
            state.bx = destinationY;
            state.cx = 0;
            blitPattern(state, false, false, 0);
            if (readVariable(state, "PM2_PT_LAST_ERROR") != 0)
                throw Error(readStringVariable(state, "PM2_PT_LAST_ERROR_TEXT"));
            const auto changed = readVariable(state, "PM2_PT_PIXEL_COUNT");
            writeVariable(state, "PM2_GR_FACE_LOADED", changed != 0 ? 1 : 0);
            writeVariable(state, "PM2_GR_FACE_X", destinationXBytes);
            writeVariable(state, "PM2_GR_FACE_Y", destinationY);
            writeVariable(state, "PM2_GR_FACE_PIXEL_COUNT", changed);
            writeStringVariable(state, "PM2_GR_LAST_RESOURCE", resource);
            writeStringVariable(state, "PM2_GR_FACE_LAST_ERROR", {});
            return changed != 0;
        } catch (const std::exception& error) {
            writeVariable(state, "PM2_GR_FACE_LOADED", 0);
            writeVariable(state, "PM2_GR_FACE_PIXEL_COUNT", 0);
            writeStringVariable(state, "PM2_GR_LAST_RESOURCE", resource);
            writeStringVariable(state, "PM2_GR_FACE_LAST_ERROR", error.what());
            return false;
        }
    };

    // WIDGRAPOPEN and WIDGRAPOPEN2 have identical backup setup except for
    // source BACKSAVE_BANK: the latter receives the bank in DX/GR_F(1,bx).
    // In RPGMNS the battle calls GR_F(1,2), not GR_OPEN; omitting this
    // path means GR_CLOSE cannot restore either combat parameter window.
    const auto beginGraphBackup = [this, clearGraphWids](
                                      PmBasicAbiState& state, int backupBank) {
        if (!validPatternBank(backupBank))
            throw Error("WIDGRAP BACKSAVE_BANK outside PT1 bank range");
        selectedPatternBank_ = backupBank;
        video_.legacyWritePage().selectedBank = backupBank;
        clearPattern(state);
        writeVariable(state, "PM2_PTBK_BANK", backupBank);
        graphFrameBackings_.clear();
        writeVariable(state, "PM2_GR_BACKUP_BANK", backupBank);
        writeVariable(state, "PM2_GR_BACKUP_COUNT", 0);
        writeVariable(state, "PM2_GR_BACKUP_ACTIVE", 1);
        writeVariable(state, "PM2_GR_BACKUP_PAGE",
                      static_cast<int>(video_.writePage()));
        clearGraphWids(state);
        writeVariable(state, "PM2_GR_OPEN", 1);
        writeVariable(state, "PM2_GR_WINDOW_TYPE", 0);
        writeVariable(state, "PM2_GR_WINDOW_HANDLE", 0);
    };
    nativeApi_.registerFunction("GR_OPEN", [beginGraphBackup](PmBasicAbiState& state) {
        beginGraphBackup(state, 0); // WIDGRAPOPEN: BACKSAVE_BANK=0
    });
    nativeApi_.registerFunction("GRPOPEN", [this, snapshotGraph, assignGraphHandle](PmBasicAbiState& state) {
        const int handle = assignGraphHandle(state, state.bx, state.ax);
        writeVariable(state, "PM2_GR_WINDOW_TYPE", state.ax);
        writeVariable(state, "PM2_GR_WINDOW_HANDLE", handle);
        writeVariable(state, "PM2_GR_OPEN", 1);
        snapshotGraph(state, 1, state.ax, handle == 0 ? untrackedGraph : handle);
    });
    nativeApi_.registerFunction("GRPUPD", [updateGraph](PmBasicAbiState& state) {
        updateGraph(state, 1);
    });
    nativeApi_.registerFunction("GR_CLOSE", [this](PmBasicAbiState& state) {
        // KOSO4/WIDGRAP.ASM WIDGRAPCLOSE -> BACK_LOAD restores the source
        // frame rectangles LAST-IN-FIRST-OUT. BACK_LOAD calls C1PATPUT
        // without VRAM_ASSIGN; use the current SSGR destination (ARA001 if
        // PIC(11) intervened, otherwise the current hardware write page).
        // Neither saved coordinates nor the display/write page are changed.
        if (readVariable(state, "PM2_GR_BACKUP_ACTIVE") != 0) {
            const int bank = readVariable(state, "PM2_GR_BACKUP_BANK");
            selectedPatternBank_ = bank;
            video_.legacyWritePage().selectedBank = bank;
            auto draw = state;
            for (int slot = readVariable(state, "PM2_GR_BACKUP_COUNT") - 1; slot >= 0; --slot) {
                draw.ax = 0; draw.bx = 0; draw.cx = slot;
                blitPattern(draw, false, true, 0); // C1PATPUT uses the stored origin
            }
            selectedPatternBank_ = 0;
            video_.legacyWritePage().selectedBank = 0;
            writeVariable(state, "PM2_PTBK_BANK", 0);
            graphFrameBackings_.clear();
            // WIDGRAPCLOSE clears FLAG_BACKUP, not BACK_COUNT. The next
            // WIDGRAPOPEN/OPEN2 resets the count and clears its bank.
            writeVariable(state, "PM2_GR_BACKUP_ACTIVE", 0);
        }
        writeVariable(state, "PM2_GR_OPEN", 0);
    });
    nativeApi_.registerFunction("GRPCLS", [this](PmBasicAbiState& state) {
        // V98DSPST VRMCLR writes 40 words per scanline to all four
        // ARAVRM planes. KS2TBL maps ARAVRM to the hardware write page.
        auto& page = video_.legacyWritePage();
        std::fill(page.indexedPixels.begin(), page.indexedPixels.end(), 0U);
        std::fill(page.alpha.begin(), page.alpha.end(), 255U);
        page.active = true;
        page.fullScreen = true;
        page.record = -1;
        page.resource.clear();
        page.sourceScript = state.sourceScript;
        page.sourceLine = state.sourceLine;
    });
    nativeApi_.registerFunction("GR_F",
        [this, snapshotGraph, assignGraphHandle, blitGraphFace, beginGraphBackup,
         captureGraphFrame, assignGraphVram, drawGraphBaseFrame](PmBasicAbiState& state) {
            // BBCTOOL3 GR_F compares AL; unmatched selectors return with
            // no write to the PM-BASIC register bank.
            const auto function = static_cast<std::uint8_t>(state.ax);
            if (function < 1 || function > 6) return;
            const auto sourceString = [&]() {
                // GR_F_02F/03F/06F load DS:REG_SI, not a host string
                // named SI. In particular RPGMNS/RPGMEN store pointers.
                if (state.callOrigin == PmBasicAbiCallOrigin::Source && state.readGuestString)
                    return state.readGuestString(static_cast<std::uint16_t>(state.si));
                return state.stringArguments.empty()
                    ? readStringVariable(state, "SI") : state.stringArguments.front();
            };
            writeVariable(state, "PM2_GR_LAST_FUNCTION", function);
            if (function != 1) assignGraphVram(state);
            switch (function) {
            case 1:
                writeVariable(state, "PM2_GR_SAVE_BANK", state.bx);
                beginGraphBackup(state, state.bx); // WIDGRAPOPEN2
                break;
            case 2: {
                const auto resource = sourceString();
                (void)blitGraphFace(state, resource,
                                    readVariable(state, "IGRP_X"),
                                    readVariable(state, "IGRP_Y"));
                break;
            }
            case 3:
            case 6: {
                const auto name = sourceString();
                const auto nameIndex = readVariable(state, "PM2_GR_NAME_COUNT");
                if (nameIndex < 0 || nameIndex >= 32) {
                    throw Error("graph name count is outside 0..32");
                }
                writeStringVariable(state, "PM2_GR_NAME", name);
                writeVariable(state, "PM2_GR_NAME_ACTIVE", 1);
                writeVariable(state, "PM2_GR_NAME_X", readVariable(state, "IGRP_X"));
                writeVariable(state, "PM2_GR_NAME_Y", readVariable(state, "IGRP_Y"));
                writeVariable(state, "PM2_GR_NAME_COLOR", 15);
                writeVariable(state, "PM2_GR_NAME_SIZE", 0);
                writeVariable(state, "PM2_GR_NAME_WINDOW_TYPE", function == 6 ? 0 : 1);
                writeVariable(state, "PM2_GR_NAME_HANDLE",
                              readVariable(state, "PM2_GR_WINDOW_HANDLE"));
                writeStringVariable(state, graphNameKey("TEXT", nameIndex), name);
                writeVariable(state, graphNameKey("X", nameIndex),
                              readVariable(state, "IGRP_X"));
                writeVariable(state, graphNameKey("Y", nameIndex),
                              readVariable(state, "IGRP_Y"));
                writeVariable(state, graphNameKey("COLOR", nameIndex), 15);
                writeVariable(state, graphNameKey("SIZE", nameIndex), 0);
                writeVariable(state, graphNameKey("TYPE", nameIndex),
                              function == 6 ? 0 : 1);
                writeVariable(state, graphNameKey("HANDLE", nameIndex),
                              readVariable(state, "PM2_GR_WINDOW_HANDLE"));
                writeVariable(state, "PM2_GR_NAME_COUNT", nameIndex + 1);
                const int nameX = readVariable(state, "IGRP_X");
                const int nameY = readVariable(state, "IGRP_Y");
                const auto drawName = [&](int x, int y, int color) {
                    return Pc98VideoGraph::rasterizeName(
                        video_.legacyWritePage(), pc98GlyphAtlas_.get(),
                        name, x, y, color, 0,
                        state.sourceScript, state.sourceLine);
                };
                Pc98VtxRasterResult raster;
                if (function == 3) {
                    // WIDGR_NAME: BACK_SAVE -> WID_FLAME_GRAPH ->
                    // WID_FRAME_G_PNAME/GRPLOC, not the NOFRM text path.
                    captureGraphFrame(state, nameX, nameY, 24, 32);
                    (void)drawGraphBaseFrame(state, nameX, nameY, 24, 32);
                    raster = drawName(nameX + 1, nameY + 8, 15);
                } else {
                    // WIDGR_NAME_NOFRM draws two black shadow passes,
                    // then the white foreground at the unshifted origin.
                    const auto shadow2 = drawName(nameX, nameY + 2, 0);
                    const auto shadow1 = drawName(nameX, nameY + 1, 0);
                    raster = drawName(nameX, nameY, 15);
                    raster.success = raster.success &&
                                     shadow1.success && shadow2.success;
                }
                writeVariable(state, "PM2_GR_NAME_SOURCE_RASTERIZED",
                              raster.success ? 1 : 0);
                writeVariable(state,
                              graphNameKey("SOURCE_RASTERIZED", nameIndex),
                              raster.success ? 1 : 0);
                break;
            }
            case 4: {
                const auto expression = state.bx;
                // WIDGR_FGIRL stores WD_FACE_GIRL, then WIDFACEGIRL
                // refreshes WD_GIRL_AGE from P_NENREI before PT_FACE_GIRL_FLNM.
                const auto age = runtime_.numericVariables().contains("P_NENREI")
                    ? readVariable(state, "P_NENREI") : 10;
                writeVariable(state, "PM2_WD_FACE_GIRL", expression);
                writeVariable(state, "PM2_WD_GIRL_AGE", age);
                const bool young = static_cast<std::uint16_t>(age) <= 13U;
                std::string filename = young ? "FACE10" : "FACE14";
                const auto faceByte = static_cast<std::uint8_t>(expression + 'A');
                if (faceByte != 0) filename.push_back(static_cast<char>(faceByte));
                if (state.callOrigin == PmBasicAbiCallOrigin::Source && state.writeStringVariable)
                    state.writeStringVariable(young ? "__PM2_FACE10_FILENAME" : "__PM2_FACE14_FILENAME", filename);
                const auto resource = filename + ".PT1";
                writeVariable(state, "PM2_GR_FACE_EXPRESSION", expression);
                (void)blitGraphFace(state, resource,
                                    readVariable(state, "IGRP_X"),
                                    readVariable(state, "IGRP_Y"));
                break;
            }
            case 5: {
                const int handle = assignGraphHandle(state, state.cx, state.bx);
                writeVariable(state, "PM2_GR_WINDOW_TYPE", state.bx);
                writeVariable(state, "PM2_GR_WINDOW_HANDLE", handle);
                writeVariable(state, "PM2_GR_OPEN", 1);
                // BBCTOOL3.ASM GR_F_05F routes to WIDGRAP_NOFRM. That source
                // entry calls WID_PR_OPEN_VAL directly; unlike WIDGRAP it
                // never calls WID_PR_FRAME, so it must not capture or paint
                // the enclosing 24-byte graph window.
                snapshotGraph(state, 1, state.bx,
                              handle == 0 ? untrackedGraph : handle, -1, false);
                break;
            }
            default:
                throw Error("GR_F function is outside implemented source dispatch 1..6");
            }
        });

    nativeApi_.registerFunction("PROFILE", [snapshotGraph](PmBasicAbiState& state) {
        snapshotGraph(state, 6, 6, profileGraph);
    });
    nativeApi_.registerFunction("PROPROPEN", [snapshotGraph, assignGraphHandle](PmBasicAbiState& state) {
        const int handle = assignGraphHandle(state, state.bx, state.ax);
        snapshotGraph(state, 7, state.ax, handle == 0 ? untrackedGraph : handle);
    });
    nativeApi_.registerFunction("PROPRUPD", [updateGraph](PmBasicAbiState& state) {
        updateGraph(state, 7);
    });
    nativeApi_.registerFunction("STATUS", [snapshotGraph, assignGraphHandle](PmBasicAbiState& state) {
        // BBCOMPIL leaves CX=10 and DX=DS at the STATUS leaf. DS is the
        // virtual DATA selector here; it is never used to draw STATUS.
        const auto cpu = asm98::pmBasicCode01Call(0, kPc98VirtualDataSelector);
        assignGraphHandle(state, cpu.cx, cpu.dx);
        snapshotGraph(state, 8, 8, statusGraph, 7);
    });
    nativeApi_.registerFunction("PROLONG", [snapshotGraph](PmBasicAbiState& state) {
        snapshotGraph(state, 9, 9, longNameGraph);
    });
    nativeApi_.registerFunction("PRICON", [this, snapshotGraph](
                                                PmBasicAbiState& state) {
        constexpr int handle = iconGraph;
        snapshotGraph(state, 10, 10, handle);
        const auto count = readVariable(state, graphKey("COUNT", handle));
        const auto x = readVariable(state, graphKey("X", handle));
        const auto y = readVariable(state, graphKey("Y", handle));
        std::size_t pixels = 0U;
        if (pc98VisualCatalog_ != nullptr) {
            for (int row = 0; row < count; ++row) {
                const auto iconId = readVariable(
                    state, graphKey("STYLE", handle, row));
                const auto icon = pc98VisualCatalog_->itemIcon(iconId);
                if (icon.status != Pc98ItemIconLookupStatus::Available ||
                    icon.image == nullptr) continue;
                const int iconX = x +
                    Pc98ProfileStatusLayout::iconLeftInsetBytes +
                    Pc98ProfileStatusLayout::iconRasterOffsetBytes;
                const int iconY = y +
                    Pc98ProfileStatusLayout::iconTopInsetScanlines +
                    Pc98ProfileStatusLayout::iconRowHeightScanlines * row;
                const auto iconPixels = Pc98VideoGraph::rasterizeIcon(
                    video_.legacyWritePage(), *icon.image, iconX, iconY,
                    state.sourceScript, state.sourceLine);
                pixels += iconPixels;
                if (iconPixels > 0U)
                    writeVariable(state,
                        graphKey("ICON_SOURCE_RASTERIZED", handle, row), 1);
            }
        }
        writeVariable(state, "PM2_GRAPH_ICON_PIXELS",
            static_cast<std::int32_t>(std::min<std::size_t>(
                pixels, static_cast<std::size_t>(
                           std::numeric_limits<std::int32_t>::max()))));
        if (pixels > 0U)
            writeVariable(state, graphKey("SOURCE_RASTERIZED", handle), 1);
    });
    nativeApi_.registerFunction("GOLDOPEN", [snapshotGraph, assignGraphHandle](PmBasicAbiState& state) {
        const int handle = assignGraphHandle(state, state.bx, state.ax);
        snapshotGraph(state, 11, state.ax, handle == 0 ? untrackedGraph : handle);
    });
    nativeApi_.registerFunction("GOLDUPD", [updateGraph](PmBasicAbiState& state) {
        updateGraph(state, 11);
    });
    nativeApi_.registerFunction("WWFRAME", [this](PmBasicAbiState& state) {
        // BBCTOOL3 publishes only REG_AX for the full-WORD query 100.
        // Internal draw coordinates are CPU temporaries, not PM-BASIC registers.
        const auto saved = state.registers();
        const auto function = state.ax;
        (void)composeFrame(state, function);
        const auto returned = state.ax;
        for (std::size_t i = 0; i < saved.size(); ++i)
            state.setRegister(i, saved[i]);
        if (function == 100) state.ax = returned;
    });
    nativeApi_.registerFunction("WWPROF", [this](PmBasicAbiState& state) {
        const auto saved = state.registers();
        (void)composeProfile(state, state.ax);
        for (std::size_t i = 0; i < saved.size(); ++i)
            state.setRegister(i, saved[i]);
    });
    nativeApi_.registerFunction("WWGIRL", [this](PmBasicAbiState& state) {
        const auto saved = state.registers();
        const auto selector = static_cast<std::uint8_t>(state.ax);
        // Unmatched AL falls through to WWGIRL_1F in BBCTOOL3.
        const auto function = selector >= 1 && selector <= 8 ? selector : 1;
        if (function == 1) {
            (void)composeGirl(state, function, state.bx, state.cx, state.dx,
                              state.si, state.di, state.bp);
        } else {
            (void)composeGirl(state, function);
        }
        const auto returned = state.ax;
        for (std::size_t i = 0; i < saved.size(); ++i)
            state.setRegister(i, saved[i]);
        if (function == 6) state.ax = returned;
    });

    nativeApi_.registerFunction("WWTOUR", [this, drawGraphBaseFrame](PmBasicAbiState& state) {
        const auto function = static_cast<std::uint16_t>(state.ax);
        // WIDTOUR: DEC AX; unsigned jump table bounds check, RET.
        if (function < 1 || function > 13) {
            state.ax = pc98SignedWordProjection(static_cast<std::uint16_t>(function - 1));
            return;
        }
        tournament_.operation = function;
        writeVariable(state, "PM2_TOUR_FUNCTION", function);

        const auto setElementAttribute = [this](int round, int elementNumber,
                                                 std::uint8_t attribute) {
            constexpr std::array<int, 4> elementCounts{16, 8, 4, 1};
            if (round < 1 || round > static_cast<int>(elementCounts.size())) return;
            if (elementNumber < 1 ||
                elementNumber > elementCounts[static_cast<std::size_t>(round - 1)]) {
                return;
            }
            tournamentElementAttributes_[static_cast<std::size_t>(round - 1)]
                                        [static_cast<std::size_t>(elementNumber - 1)] =
                attribute;
        };
        const auto setBracketElement = [&setElementAttribute](int round, int group,
                                                               int winnerSide) {
            if (round < 1 || round > 4 || group < 1) return;
            // ELE_SET falls through to KOH victory for any state other than 2/3.
            if (winnerSide != 2 && winnerSide != 3) winnerSide = 1;
            const int firstElement = (group - 1) * 2 + 1;
            if (winnerSide == 3) {
                setElementAttribute(round, firstElement, 1U);
                setElementAttribute(round, firstElement + 1, 1U);
                return;
            }
            setElementAttribute(round, firstElement,
                                winnerSide == 1 ? 1U : 0U);
            setElementAttribute(round, firstElement + 1,
                                winnerSide == 2 ? 1U : 0U);

            // ELE_SET leaves ELE_NUMBER on the second element after writing
            // the current pair. Only OTSU_KACHI decrements it: the feeder
            // branches to clear belong to the LOSER, not always the first.
            const int sourceElementNumber = firstElement +
                (winnerSide == 1 ? 1 : 0);
            if (round == 2) {
                setElementAttribute(1, sourceElementNumber * 2, 0U);
                setElementAttribute(1, sourceElementNumber * 2 - 1, 0U);
            } else if (round == 3) {
                setElementAttribute(2, sourceElementNumber * 2, 0U);
                setElementAttribute(2, sourceElementNumber * 2 - 1, 0U);
                const int firstFeeder = sourceElementNumber * 4 - 3;
                for (int offset = 0; offset < 4; ++offset) {
                    setElementAttribute(1, firstFeeder + offset, 0U);
                }
            }
        };

        const auto validateSlot = [](std::int32_t slot) {
            if (slot < 1 || slot > 16) {
                throw Error("WWTOUR tournament slot is outside 1..16");
            }
            return static_cast<std::size_t>(slot - 1);
        };
        const auto characterForSlot = [this, &validateSlot](std::int32_t slot) {
            return tournament_.entryCharacters[validateSlot(slot)];
        };
        const auto setCurrentMatch = [this, &validateSlot, &characterForSlot](std::int32_t group) {
            if (group < 1 || group > tournament_.groupCount || group > 8) {
                throw Error("WWTOUR group is outside the current round");
            }
            const auto index = static_cast<std::size_t>(group - 1);
            const auto leftSlot = tournament_.leftSlots[index];
            const auto rightSlot = tournament_.rightSlots[index];
            (void)validateSlot(leftSlot);
            (void)validateSlot(rightSlot);
            tournament_.currentGroup = group;
            tournament_.lastLeftSlot = leftSlot;
            tournament_.lastRightSlot = rightSlot;
            tournament_.lastLeftCharacter = characterForSlot(leftSlot);
            tournament_.lastRightCharacter = characterForSlot(rightSlot);
        };
        const auto publish = [this, &state]() {
            writeVariable(state, "PM2_TOUR_ACTIVE", tournament_.active ? 1 : 0);
            writeVariable(state, "PM2_TOUR_ROUND", tournament_.round);
            writeVariable(state, "PM2_TOUR_GROUP_COUNT", tournament_.groupCount);
            writeVariable(state, "PM2_TOUR_GROUP", tournament_.currentGroup);
            writeVariable(state, "PM2_TOUR_RESULT_SIDE", tournament_.lastResultSide);
            writeVariable(state, "PM2_TOUR_LEFT_SLOT", tournament_.lastLeftSlot);
            writeVariable(state, "PM2_TOUR_RIGHT_SLOT", tournament_.lastRightSlot);
            writeVariable(state, "PM2_TOUR_LEFT_CHARACTER", tournament_.lastLeftCharacter);
            writeVariable(state, "PM2_TOUR_RIGHT_CHARACTER", tournament_.lastRightCharacter);
        };

        switch (function) {
        case 1: // tournament window/setup; source clears per-entry result tags.
            tournament_.active = true;
            tournament_.entryResults.fill(0);
            for (auto& round : tournamentElementAttributes_) round.fill(0U);
            break;
        case 2: // direct presentation of one bracket result.
            if (state.bx < 1 || state.bx > 4) {
                throw Error("WWTOUR op2 round is outside 1..4");
            }
            tournament_.round = state.bx;
            tournament_.lastResultSide = state.dx;
            // TOUR_SHOW only writes LEVEL/LINK/JYOUTAI; KUMI_TAG is not
            // called here. The cached pair belongs to TOUR_1GET (op 6).
            tournament_.currentGroup = state.cx;
            setBracketElement(state.bx, state.cx, state.dx);
            break;
        case 3: { // set one displayed entrant name.
            const auto index = validateSlot(state.bx);
            std::string entrantName;
            // TOUR_NAME stores REG_CX as ENTRY_NAMEADRS. Empty text is a
            // valid string; stale host argument mirrors are not authoritative.
            if (state.callOrigin == PmBasicAbiCallOrigin::Source && state.readGuestString) {
                entrantName = state.readGuestString(static_cast<std::uint16_t>(state.cx));
            } else if (!state.stringArguments.empty()) {
                entrantName = state.stringArguments.front();
            }
            tournament_.entryNames[index] = std::move(entrantName);
            break;
        }
        case 4: { // set slot -> character-id mapping.
            // TOUR_CHAR_SET: unsigned (BX-1) bounds check; store CL only.
            const auto index = static_cast<std::uint16_t>(state.bx - 1);
            state.ax = 3; // WIDTOUR's decremented selector is not changed.
            if (index >= tournament_.entryCharacters.size()) {
                state.bx = pc98SignedWordProjection(index);
                break;
            }
            tournament_.entryCharacters[index] = static_cast<std::uint8_t>(state.cx);
            break;
        }
        case 5: { // build round bracket from fixed slots / previous winners.
            const auto round = state.bx;
            if (round < 1 || round > 4) {
                throw Error("WWTOUR round is outside 1..4");
            }
            const auto groupCount = 8 >> (round - 1);
            tournament_.round = round;
            tournament_.groupCount = groupCount;
            tournament_.currentGroup = groupCount + 1; // TOURNAMENT_SETUP increments TOUR_LINK after every pair
            tournament_.lastResultSide = 3;
            if (round == 1) {
                for (int group = 0; group < groupCount; ++group) {
                    tournament_.leftSlots[static_cast<std::size_t>(group)] = group * 2 + 1;
                    tournament_.rightSlots[static_cast<std::size_t>(group)] = group * 2 + 2;
                }
            } else {
                for (int group = 0; group < groupCount; ++group) {
                    const auto left = tournament_.winners[static_cast<std::size_t>(group * 2)];
                    const auto right = tournament_.winners[static_cast<std::size_t>(group * 2 + 1)];
                    if (left < 1 || left > 16 || right < 1 || right > 16) {
                        throw Error("WWTOUR next round requested before prior winners exist");
                    }
                    tournament_.leftSlots[static_cast<std::size_t>(group)] = left;
                    tournament_.rightSlots[static_cast<std::size_t>(group)] = right;
                }
            }
            tournament_.active = true;
            for (int group = 1; group <= groupCount; ++group) {
                setBracketElement(round, group, 3);
            }
            state.ax = groupCount; // source publishes the round's match count.
            break;
        }
        case 6: { // resolve one bracket link and daughter side.
            setCurrentMatch(state.bx);
            state.cx = tournament_.lastLeftSlot;
            state.dx = tournament_.lastRightSlot;
            state.si = tournament_.lastLeftCharacter;
            state.di = tournament_.lastRightCharacter;
            state.ax = tournament_.lastLeftCharacter == 1 ? 1
                       : tournament_.lastRightCharacter == 1 ? 2 : 0;
            break;
        }
        case 7: // ENTRY_TAG_BOX_SHOCK draws in the presentation dispatch below.
            break;
        case 8: { // record winner for round/link.
            if (state.bx != 1 && state.bx != 2) {
                throw Error("WWTOUR winner side is outside 1..2");
            }
            if (state.cx != tournament_.round) {
                throw Error("WWTOUR result round does not match current bracket");
            }
            if (state.dx < 1 || state.dx > tournament_.groupCount || state.dx > 8)
                throw Error("WWTOUR result group is outside the current round");
            // KUMI_TAG_VICTORY reads the bracket tables directly; unlike
            // KUMI_TAG it does not change ENTRY_CHAR_KOH/OTSU or TEAM_KOH/OTSU.
            tournament_.currentGroup = state.dx;
            tournament_.lastResultSide = state.bx;
            const auto groupIndex = static_cast<std::size_t>(state.dx - 1);
            const auto left = tournament_.leftSlots[groupIndex];
            const auto right = tournament_.rightSlots[groupIndex];
            const auto winnerSlot = state.bx == 1 ? left : right;
            const auto loserSlot = state.bx == 1 ? right : left;
            tournament_.winners[groupIndex] = winnerSlot;
            tournament_.entryResults[validateSlot(winnerSlot)] = 1;
            tournament_.entryResults[validateSlot(loserSlot)] = 2;
            setBracketElement(state.cx, state.dx, state.bx);
            break;
        }
        case 9: // final champion / runner-up.
            // TOUR_OFFSIDE: final-round check is commented out in source.
            // Always returns AX=1, and uses the pair cached by TOUR_1GET.
            // Only JYOUTAI=2 selects the right side as winner.
            if (tournament_.lastResultSide != 2) {
                state.si = tournament_.lastLeftCharacter;
                state.di = tournament_.lastRightCharacter;
            } else {
                state.si = tournament_.lastRightCharacter;
                state.di = tournament_.lastLeftCharacter;
            }
            state.ax = 1;
            break;
        case 10: { // TOUR_CHAR_GET: unsigned slot bounds, zero-extended byte.
            const auto index = static_cast<std::uint16_t>(state.bx - 1);
            state.ax = 9;
            state.cx = index < tournament_.entryCharacters.size()
                           ? static_cast<std::uint8_t>(tournament_.entryCharacters[index]) : 0;
            if (index >= tournament_.entryCharacters.size())
                state.bx = pc98SignedWordProjection(index);
            break;
        }
        case 11: // redraw bracket.
            break;
        case 12: { // find target character's current link and opponent.
            const auto targetCharacter = static_cast<std::uint8_t>(state.bx);
            state.dx = state.bx; // MOV DX,BX, compare DL to byte entries.
            bool found = false;
            // _WWTOUR12 scans the left-side list first, then the right-side
            // list. It returns BX=group and CX=opponent without touching the
            // cached current-pair globals used by _WWTOUR9.
            for (int pass = 0; pass < 2 && !found; ++pass) {
                for (int group = 1; group <= tournament_.groupCount; ++group) {
                    const auto index = static_cast<std::size_t>(group - 1);
                    const auto leftSlot = tournament_.leftSlots[index];
                    const auto rightSlot = tournament_.rightSlots[index];
                    const auto leftCharacter = characterForSlot(leftSlot);
                    const auto rightCharacter = characterForSlot(rightSlot);
                    const auto candidate = pass == 0 ? leftCharacter : rightCharacter;
                    if (candidate != targetCharacter) continue;
                    state.bx = group;
                    state.si = group;
                    state.cx = pass == 0 ? rightCharacter : leftCharacter;
                    found = true;
                    break;
                }
            }
            state.ax = found ? 1 : 0;
            if (!found && tournament_.groupCount > 0) {
                // Both LOOP scans exhausted: CX=0, SI past last group,
                // BX remains the final right-side zero-based entry offset.
                state.cx = 0;
                state.si = tournament_.groupCount + 1;
                state.bx = tournament_.rightSlots[static_cast<std::size_t>(tournament_.groupCount - 1)] - 1;
            }
            break;
        }
        case 13: // source display/present helper.
            break;
        default:
            throw Error("WWTOUR function is outside PC-98 retail dispatch 1..13");
        }
        publish();
        std::size_t sourcePixels = 0U;
        std::string diagnostic;
        bool drewFullBracket = false;
        bool drewShockPhase = false;
        const std::string nameErrorKey = video_.writePage() == HardwarePage::Page0
            ? "PM2_TOUR_NAME_ERROR_MASK_0" : "PM2_TOUR_NAME_ERROR_MASK_1";
        // WIDTOUR.ASM calls ELE_ALL_PLOT only for ops 2, 5, 8, and 11.
        // Op3 draws one name cell; op13 restores only the white line layer.
        // Op7 toggles the two current entrant boxes in four paced phases.
        // Queries and state setup must leave the active page untouched.
        switch (function) {
        case 2:
        case 5:
        case 8:
        case 11:
            sourcePixels = Pc98VideoGraph::rasterizeTournament(
                video_.legacyWritePage(), tournament_,
                tournamentElementAttributes_, pc98GlyphAtlas_.get(),
                pc98VisualCatalog_.get(), state.sourceScript, state.sourceLine,
                diagnostic);
            if (readVariable(state, nameErrorKey) != 0) {
                diagnostic = "Tournament entrant text is missing from this source page";
            }
            drewFullBracket = true;
            break;
        case 3: {
            // ENTRY_NAME_BOX -> WID_FLAME_TOUR_NAME -> BASE_FLAME.
            // The normal corner painter selects resident bank 15, NUM=72.
            const auto origin = Pc98TournamentLayout::entryBoxOrigin(state.bx);
            sourcePixels = drawGraphBaseFrame(state, origin.xBytes, origin.yScanline,
                Pc98TournamentLayout::entryBoxWidthBytes,
                Pc98TournamentLayout::entryBoxHeightScanlines);
            sourcePixels += Pc98VideoGraph::rasterizeTournamentEntryName(
                video_.legacyWritePage(), tournament_, state.bx,
                pc98GlyphAtlas_.get(), pc98VisualCatalog_.get(),
                state.sourceScript, state.sourceLine, diagnostic);
            {
                const auto bit = 1 << (state.bx - 1);
                const auto previous = readVariable(state, nameErrorKey);
                writeVariable(state, nameErrorKey, diagnostic.empty()
                    ? previous & ~bit : previous | bit);
                if (!diagnostic.empty())
                    writeVariable(state, "PM2_TOUR_SOURCE_RASTERIZED", 0);
            }
            break;
        }
        case 13:
            sourcePixels = Pc98VideoGraph::rasterizeTournamentDecorations(
                video_.legacyWritePage(), state.sourceScript, state.sourceLine);
            break;
        case 7: {
            constexpr int kShockPhases = 4;
            constexpr int kShockWaitTicks = 2;
            // WIDTOUR::ENTRY_TAG_BOX_SHOCK calls TMVWAT (VSYNCC)
            // after each BOXNOT pair. BASIC TIMER1 uses VSYNC2.
            auto phase = readVariable(state, "PM2_TOUR_SHOCK_PHASE");
            int leftSlot = 0;
            int rightSlot = 0;
            if (readVariable(state, "PM2_TOUR_SHOCK_ACTIVE") == 0) {
                leftSlot = tournament_.lastLeftSlot;
                rightSlot = tournament_.lastRightSlot;
                (void)validateSlot(leftSlot);
                (void)validateSlot(rightSlot);
                phase = 0;
                writeVariable(state, "PM2_TOUR_SHOCK_ACTIVE", 1);
                writeVariable(state, "PM2_TOUR_SHOCK_PHASE", 0);
                writeVariable(state, "PM2_TOUR_SHOCK_LEFT_SLOT", leftSlot);
                writeVariable(state, "PM2_TOUR_SHOCK_RIGHT_SLOT", rightSlot);
                writeVariable(state, "PM2_TOUR_SHOCK_WAIT_CALLS", 0);
                writeVariable(state, "PM2_TOUR_SHOCK_WAIT_TICKS", 0);
            } else {
                leftSlot = readVariable(state, "PM2_TOUR_SHOCK_LEFT_SLOT");
                rightSlot = readVariable(state, "PM2_TOUR_SHOCK_RIGHT_SLOT");
                (void)validateSlot(leftSlot);
                (void)validateSlot(rightSlot);
            }
            if (phase < 0 || phase > kShockPhases) {
                throw Error("WWTOUR op7 shock phase is outside 0..4");
            }

            if (interactive_ && phase > 0) {
                const auto remaining = std::max<std::int32_t>(
                    0, readVariable(state, "PM2_VSYNC_MAIN_REMAINING"));
                if (hostWaitResumeNative_ != "WWTOUR" || remaining > 0) {
                    state.yield = true;
                    state.repeatOnYield = true;
                    state.yieldReason = "WWTOUR shock wait";
                    return;
                }
                hostWaitResumeNative_.clear();
            }

            if (phase == kShockPhases) {
                writeVariable(state, "PM2_TOUR_SHOCK_ACTIVE", 0);
                return;
            }

            const auto drawPhase = [&]() {
                sourcePixels += Pc98VideoGraph::rasterizeTournamentShockPhase(
                    video_.legacyWritePage(), leftSlot, rightSlot,
                    state.sourceScript, state.sourceLine);
                ++phase;
                writeVariable(state, "PM2_TOUR_SHOCK_PHASE", phase);
                writeVariable(state, "PM2_TOUR_SHOCK_WAIT_CALLS",
                              readVariable(state, "PM2_TOUR_SHOCK_WAIT_CALLS") + 1);
                writeVariable(state, "PM2_TOUR_SHOCK_WAIT_TICKS",
                              readVariable(state, "PM2_TOUR_SHOCK_WAIT_TICKS") +
                                  kShockWaitTicks);
                drewShockPhase = true;
            };

            if (interactive_) {
                drawPhase();
                writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", kShockWaitTicks);
                writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 1);
                state.yield = true;
                state.repeatOnYield = true;
                state.yieldReason = "WWTOUR shock wait";
            } else {
                while (phase < kShockPhases) drawPhase();
                writeVariable(state, "PM2_TOUR_SHOCK_ACTIVE", 0);
            }
            break;
        }
        default:
            return;
        }
        if (function != 7 || drewShockPhase) {
            writeVariable(state, "PM2_TOUR_SOURCE_PIXELS",
                          static_cast<std::int32_t>(std::min<std::size_t>(
                              sourcePixels, static_cast<std::size_t>(
                                  std::numeric_limits<std::int32_t>::max()))));
            if (drewFullBracket) {
                writeVariable(state, "PM2_TOUR_SOURCE_RASTERIZED",
                              tournament_.active && diagnostic.empty() ? 1 : 0);
            }
            writeVariable(state, "PM2_TOUR_LAST_RASTER_ERROR",
                          diagnostic.empty() ? 0 : 1);
            writeStringVariable(state, "PM2_TOUR_LAST_RASTER_ERROR_TEXT",
                                std::move(diagnostic));
        }
    });

    nativeApi_.registerFunction("WWIVENT", [this](PmBasicAbiState& state) {
        const auto function = state.ax;
        const auto type = state.bx;
        // WIDIVENT checks the unsigned type and selector, then returns.
        // Unmodeled scratch fields for an invalid selector are not published.
        if (type < 0 || type > 1 || function < 1 || function > 7) return;

        const auto setType = [this, &state, type]() {
            // WIDIVENT owns separate TBLXP/TBLYP words for each size.
            // Old host checkpoints have only the currently selected location.
            const auto xKey = indexedName("PM2_EVENT_LOC_X", type);
            const auto yKey = indexedName("PM2_EVENT_LOC_Y", type);
            const auto& variables = runtime_.numericVariables();
            event_.xBytes = variables.contains(xKey) ? readVariable(state, xKey)
                : event_.windowType == type ? event_.xBytes : 10;
            event_.y = variables.contains(yKey) ? readVariable(state, yKey)
                : event_.windowType == type ? event_.y : 200;
            event_.windowType = type;
            event_.widthBytes = type == 0 ? 25 : 35;
            event_.height = type == 0 ? 128 : 180;
        };
        const auto publish = [this, &state]() {
            writeVariable(state, "PM2_EVENT_ACTIVE", event_.active ? 1 : 0);
            writeVariable(state, "PM2_EVENT_FUNCTION", event_.operation);
            writeVariable(state, "PM2_EVENT_TYPE", event_.windowType);
            writeVariable(state, "PM2_EVENT_X", event_.xBytes);
            writeVariable(state, "PM2_EVENT_Y", event_.y);
            writeVariable(state, "PM2_EVENT_WIDTH", event_.widthBytes);
            writeVariable(state, "PM2_EVENT_HEIGHT", event_.height);
            writeVariable(state, "PM2_EVENT_SAVE_BANK", event_.saveBank);
            writeVariable(state, "PM2_EVENT_DISK_BANK", event_.diskBank);
            writeVariable(state, "PM2_EVENT_RECORD", event_.record);
            writeVariable(state, "PM2_EVENT_SOURCE_RASTERIZED",
                          event_.sourceRasterized ? 1 : 0);
            writeVariable(state, "PM2_EVENT_PIXEL_COUNT",
                          static_cast<std::int32_t>(event_.indexedPixels.size()));
            writeStringVariable(state, "PM2_EVENT_LAST_RESOURCE", event_.resource);
            writeStringVariable(state, "PM2_EVENT_SOURCE_SCRIPT", event_.sourceScript);
            writeVariable(state, "PM2_EVENT_SOURCE_LINE",
                          static_cast<std::int32_t>(event_.sourceLine));
        };
        const auto resource = [this, &state]() {
            if (!state.stringArguments.empty() && !state.stringArguments.front().empty()) {
                return state.stringArguments.front();
            }
            return readStringVariable(state, "SI");
        };
        // WIDIVENT.ASM BACKSAVE_BANK=6 (TEXTBUF rear), BACKPAT=0.
        // BACKSAVE clears that logical bank, then captures its rectangle.
        // BACKLOAD reads live slot zero, not a private PARTBUF offset.
        const auto selectEventBank = [this, &state](int bank) {
            selectedPatternBank_ = bank;
            video_.legacyWritePage().selectedBank = bank;
            writeVariable(state, "PM2_PTBK_BANK", bank);
        };
        const auto save = [this, &state, &selectEventBank](int bank) {
            event_.backupBank = bank;
            event_.backupXBytes = std::max(0, event_.xBytes - 2);
            event_.backupY = std::max(0, event_.y - 8);
            event_.backupWidthBytes = event_.widthBytes + 4;
            event_.backupHeight = event_.height + 16;
            selectEventBank(bank);
            clearPattern(state);
            event_.hasBackup = captureWindowBankRect(state, bank,
                event_.backupXBytes, event_.backupY, event_.backupWidthBytes,
                event_.backupHeight, event_.backupRecord);
            writeVariable(state, "PM2_EVENT_BACKUP_OFFSET", -1);
            writeVariable(state, "PM2_EVENT_BACKUP_BYTES", 0);
            selectEventBank(0);
        };
        const auto close = [this, &state, &selectEventBank](int bank) {
            selectEventBank(bank);
            putLiveBackupSlot(state, bank, 0);
            selectEventBank(0);
            event_.hasBackup = false;
            writeVariable(state, "PM2_EVENT_BACKUP_OFFSET", -1);
            writeVariable(state, "PM2_EVENT_BACKUP_BYTES", 0);
            event_.active = false;
            event_.sourceRasterized = false;
            event_.record = -1;
            event_.resource.clear();
            event_.indexedPixels.clear();
            event_.alpha.clear();
            writeVariable(state, "PM2_EVENT_VISIBLE_PIXELS", 0);
        };

        event_.operation = function;
        event_.sourceScript = state.sourceScript;
        event_.sourceLine = state.sourceLine;
        writeVariable(state, "PM2_WWIVENT_FUNCTION", function);
        writeVariable(state, "PM2_WWIVENT_ARG1", state.bx);
        writeVariable(state, "PM2_WWIVENT_ARG2", state.cx);
        writeVariable(state, "PM2_WWIVENT_ARG3", state.dx);

        if (function != 4 && function != 5) {
            // WID_LOCATION -> PT_VRAM_ID_ALL_ASSIGN restores the resident
            // drawing pointers after any preceding PIC(11) virtual target.
            patternDrawTarget_ = false;
            writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
            writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
        }
        switch (function) {
        case 4: // IVENT_WID_CLOS_DLD is a source RET with no state change.
            break;
        case 1: // IVENT_WID_OPEN: source saves the window, then draws the picture.
            setType();
            event_.saveBank = 6;
            event_.diskBank = 4;
            save(6);
            (void)loadEventSurface(state, resource());
            break;
        case 3: // IVENT_WID_OPEN_NOSAV: same visible layer without the save step.
            setType();
            event_.hasBackup = false;
            event_.diskBank = 4;
            (void)loadEventSurface(state, resource());
            break;
        case 2: // IVENT_WID_CLOSE
            setType();
            close(6);
            break;
        case 5: // IVENT_WID_LOC
            setType();
            event_.xBytes = std::clamp<std::int32_t>(state.cx, 0, 80);
            event_.y = std::clamp<std::int32_t>(state.dx, 0, 400);
            writeVariable(state, indexedName("PM2_EVENT_LOC_X", type), event_.xBytes);
            writeVariable(state, indexedName("PM2_EVENT_LOC_Y", type), event_.y);
            break;
        case 6: // IVENT_WID_OPEN_BK
            setType();
            event_.saveBank = state.cx;
            event_.diskBank = state.dx;
            writeVariable(state, "NOWLOAD_BANK", event_.diskBank);
            writeVariable(state, "NOWSAVE_BANK", event_.saveBank);
            save(event_.saveBank);
            (void)loadEventSurface(state, resource());
            writeVariable(state, "NOWLOAD_BANK", 4);
            writeVariable(state, "NOWSAVE_BANK",
                          6);
            break;
        case 7: // IVENT_WID_CLOSE_BK
            setType();
            event_.saveBank = state.cx;
            writeVariable(state, "NOWSAVE_BANK", event_.saveBank);
            close(event_.saveBank);
            writeVariable(state, "NOWSAVE_BANK",
                          6);
            break;
        default:
            break;
        }
        publish();
    });

}

} // namespace pm2
