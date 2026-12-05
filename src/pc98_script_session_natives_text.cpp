#include "pc98_script_session_shared.hpp"

#include <bitset>
#include <iostream>

namespace pm2 {

static void publishUnitDecimalBuffer(PmBasicAbiState& state,
                                     std::int32_t value, bool retainLeadingZeros) {
    if (state.callOrigin != PmBasicAbiCallOrigin::Source ||
        !state.writeStringVariable) return;
    const auto word = static_cast<std::uint16_t>(value);
    const auto decimal = asm98::decimalBufferWrites(word, retainLeadingZeros
        ? asm98::DecimalBufferMode::Raw : asm98::DecimalBufferMode::Compact);
    state.writeStringVariable("__PM2_VALSTR", decimal);
}

void Pc98ScriptSession::registerNativesText() {
    // BBCTOOL.ASM BBC_PRV/PRVH/PRVB use DOS character output through
    // MACLIB, outside the game's WIDTEXT dialogue layer. Project that
    // separate byte stream to the host's diagnostic console.
    const auto printDiagnosticWord = [](PmBasicAbiState& state,
                                        std::string bytes, std::string_view suffix) {
        const auto prefix = state.callOrigin == PmBasicAbiCallOrigin::Source
            ? state.readGuestString(static_cast<std::uint16_t>(state.si))
            : (state.stringArguments.empty() ? std::string{} : state.stringArguments.front());
        const std::string output = prefix + bytes.c_str() + std::string(suffix);
        if (state.callOrigin == PmBasicAbiCallOrigin::Source && state.writeStringVariable)
            state.writeStringVariable("__PM2_VALSTR", std::move(bytes));
        std::clog << output << std::flush;
    };
    nativeApi_.registerFunction("PRV", [printDiagnosticWord](PmBasicAbiState& state) {
        printDiagnosticWord(state, asm98::decimalBufferWrites(
            static_cast<std::uint16_t>(state.ax), asm98::DecimalBufferMode::SignedCompact), {});
    });
    nativeApi_.registerFunction("PRVH", [printDiagnosticWord](PmBasicAbiState& state) {
        constexpr std::string_view digits = "0123456789ABCDEF";
        const auto word = static_cast<std::uint16_t>(state.ax);
        std::string bytes;
        for (int shift : {12, 8, 4, 0})
            bytes += digits[(word >> shift) & 0x0fU];
        bytes += '\0';
        printDiagnosticWord(state, std::move(bytes), "h");
    });
    nativeApi_.registerFunction("PRVB", [printDiagnosticWord](PmBasicAbiState& state) {
        auto bytes = std::bitset<16>(static_cast<std::uint16_t>(state.ax)).to_string();
        bytes += '\0';
        printDiagnosticWord(state, std::move(bytes), "b");
    });
    nativeApi_.registerFunction("LLF", [](PmBasicAbiState&) {
        std::clog << "\r\n" << std::flush;
    });


    // WID_TEXT_CLOSE changes WIDTEXT_TYPE, but does not call TKTSTL.
    // Keep the active TALKER style separate from the frame/face selection.
    const auto currentTextWindow = [this](const PmBasicAbiState& state) {
        const auto window = readVariable(state, "PM2_TX_CURRENT");
        const auto style = readVariable(state, "PM2_TX_STYLE_CURRENT");
        const auto type = window == 4 ? 4 : validTextWindow(style) ? style : window;
        if (!validTextWindow(type)) {
            throw Error("text output has no valid current window");
        }
        return type;
    };
    // WIDTEXT TEXT_STYLE_01..19 select six resident TALKER handles.
    // CHG_HANDLE saves NOW_CLM/NOW_LIN by handle, not by window type.
    const auto activateTextStyle = [this](PmBasicAbiState& state, int type) {
        static constexpr std::array<int, 20> handles{
            0,1,2,3,4,5,5,1,3,6,1,3,1,1,2,3,1,2,3,3};
        const auto old = readVariable(state, "PM2_TX_STYLE_CURRENT");
        const auto handleKey = [](const char* name, int handle) {
            return std::string("PM2_TALKER_") + name + '[' + std::to_string(handle) + ']';
        };
        if (validTextWindow(old)) {
            const auto x = readVariable(state, textKey("TEXT_X", old)) -
                           readVariable(state, textKey("SCROLL_BASE_X", old));
            const auto step = std::max(1, readVariable(state, textKey("LINE_STEP", old)));
            const auto y = (readVariable(state, textKey("TEXT_Y", old)) -
                            readVariable(state, textKey("SCROLL_BASE_Y", old))) / step;
            writeVariable(state, handleKey("COL", handles[old]), x);
            writeVariable(state, handleKey("LIN", handles[old]), y);
        }
        // TXLC changes the resident style table, not the loaded TALKER origin.
        if (readVariable(state, textKey("LOCATE_PENDING", type)) != 0) {
            writeVariable(state, textKey("SCROLL_BASE_X", type),
                          readVariable(state, textKey("LOCATE_X", type)));
            writeVariable(state, textKey("SCROLL_BASE_Y", type),
                          readVariable(state, textKey("LOCATE_Y", type)));
            writeVariable(state, textKey("LOCATE_PENDING", type), 0);
        }
        const auto col = readVariable(state, handleKey("COL", handles[type]));
        const auto lin = readVariable(state, handleKey("LIN", handles[type]));
        const auto step = std::max(1, readVariable(state, textKey("LINE_STEP", type)));
        writeVariable(state, textKey("TEXT_X", type),
                      readVariable(state, textKey("SCROLL_BASE_X", type)) + col);
        writeVariable(state, textKey("TEXT_Y", type),
                      readVariable(state, textKey("SCROLL_BASE_Y", type)) + lin * step);
        writeVariable(state, "PM2_TX_STYLE_CURRENT", type);
    };
    // WID_TEXT_OPEN/CLOSE/STRIME copy WINDOW_STYLE_TABLE into WINDOW_TBL_TOP.
    // TXLC only changes the resident entry; the loaded frame stays unchanged
    // even when the same window is currently selected. All 19 entries use
    // the same rule; TALKER selection remains independent on TXCLOSE.
    static constexpr std::array<const char*, 11> frameFields{
        "X", "Y", "FACE", "FACE_X", "FACE_Y", "FACE_WIDTH", "FACE_HEIGHT",
        "FACE_BACKUP", "FACE_BACKUP_X", "FACE_BACKUP_Y", "WIDTH"};
    const auto loadWindowStyle = [this](PmBasicAbiState& state, int type) {
        for (const auto* field : frameFields)
            writeVariable(state, textKey(field, type),
                readVariable(state, textKey(std::string("RESIDENT_") + field, type)));
    };
    // TALKER BBSJISCHK accepts E0..FC independently of the narrower
    // physical JIS font repertoire. Timing/counts follow the source byte loop.
    const auto talkerGlyphBytes = [](std::string_view text, std::size_t offset) {
        const auto lead = static_cast<unsigned char>(text[offset]);
        const bool doubleByte = (lead >= 0x81 && lead <= 0x9f) ||
                                (lead >= 0xe0 && lead <= 0xfc);
        return doubleByte && offset + 1 < text.size() ? 2U : 1U;
    };
    const auto talkerPunctuation = [](std::string_view glyph) {
        if (glyph.size() != 2 || static_cast<unsigned char>(glyph[0]) != 0x81)
            return false;
        const auto trail = static_cast<unsigned char>(glyph[1]);
        return trail == 0x41 || trail == 0x42 || trail == 0x43 || trail == 0x44 ||
               trail == 0x48 || trail == 0x76;
    };
    const auto appendText = [this, currentTextWindow, talkerGlyphBytes, talkerPunctuation](PmBasicAbiState& state,
                                                       const std::string& text,
                                                       std::string_view nativeName) {
        if (readVariable(state, "PM2_VISUAL_CAPTURE_ACTIVE") != 0) {
            writeStringVariable(state, "PM2_VISUAL_TEXT",
                                readStringVariable(state, "PM2_VISUAL_TEXT") + text);
            return;
        }
        const auto type = currentTextWindow(state);
        if (type == 4) return; // CHECK_MACHINE_SKIP on PC-98.
        const auto bufferKey = textKey("BUFFER", type);
        const auto pendingKey = textKey("PENDING", type);
        const auto timerEnabled = readVariable(state, "FLAG_TIMER1") != 0;
        const auto talkDemo = readVariable(state, "TALKDEMO") == 55;
        const auto waitTicks = static_cast<std::uint16_t>(
            readVariable(state, "WAIT_TIMER1"));
        const bool paced = interactive_ && timerEnabled && !talkDemo &&
                           type != 4 && waitTicks != 0U;
        const auto addShownBytes = [this, &state](std::size_t byteCount) {
            const auto shown = static_cast<std::uint16_t>(
                readVariable(state, "PM2_TX_SHOW_COUNT"));
            const auto increment = static_cast<std::uint16_t>(byteCount);
            writeVariable(state, "PM2_TX_SHOW_COUNT",
                          static_cast<std::uint16_t>(shown + increment));
        };
        const auto appendVisible = [this, currentTextWindow, &state, &bufferKey,
                                    &pendingKey, &addShownBytes](
                                       std::string_view glyph) {
            addShownBytes(glyph.size());
            writeStringVariable(state, bufferKey,
                                readStringVariable(state, bufferKey) +
                                    std::string(glyph));
            writeStringVariable(state, pendingKey,
                                readStringVariable(state, pendingKey) +
                                    std::string(glyph));
            // BBCTOOL3 TXT/TXA -> WID_TEXT_PRINT -> TKTPRN. TXLF/TKTLF,
            // rather than TXT/TXA, advances the source text line.
            rasterizeTextLine(state, currentTextWindow(state), glyph, false);
        };
        if (!paced) {
            writeVariable(state, "PM2_TX_RENDER_ACTIVE", 0);
            writeStringVariable(state, "PM2_TX_RENDER_TEXT", {});
            writeStringVariable(state, "PM2_TX_RENDER_NATIVE", {});
            writeVariable(state, "PM2_TX_RENDER_OFFSET", 0);
            writeVariable(state, "PM2_TX_RENDER_WINDOW", 0);
            // Keep the non-interactive and source-disabled paths immediate.
            // The source character loop still counts the two bytes of a
            // Shift-JIS glyph in CHR_SHOW_CNT.
            const auto buffer = readStringVariable(state, bufferKey);
            const auto pending = readStringVariable(state, pendingKey);
            writeStringVariable(state, bufferKey, buffer + text);
            writeStringVariable(state, pendingKey, pending + text);
            addShownBytes(text.size());
            for (std::size_t offset = 0; offset < text.size() && text[offset] != '\0';) {
                const auto bytes = talkerGlyphBytes(text, offset);
                const auto glyph = std::string_view(text).substr(offset, bytes);
                writeVariable(state, "FLAG_KUTOHTEN", talkerPunctuation(glyph) ? 1 : 0);
                offset += bytes;
            }
            rasterizeTextLine(state, type, text, false);
            return;
        }

        const auto active = readVariable(state, "PM2_TX_RENDER_ACTIVE") != 0;
        // A repeated pending source native must use its initial argument.
        // Guest string pointers may be rewritten during a glyph/timer wait.
        std::string stableText = text;
        if (!active) {
            writeVariable(state, "PM2_TX_RENDER_ACTIVE", 1);
            writeStringVariable(state, "PM2_TX_RENDER_TEXT", text);
            writeStringVariable(state, "PM2_TX_RENDER_NATIVE",
                                std::string(nativeName));
            writeVariable(state, "PM2_TX_RENDER_OFFSET", 0);
            writeVariable(state, "PM2_TX_RENDER_WINDOW", type);
        } else {
            const bool sameCall =
                readStringVariable(state, "PM2_TX_RENDER_NATIVE") == nativeName &&
                readVariable(state, "PM2_TX_RENDER_WINDOW") == type;
            if (!sameCall || (!state.retryingPendingCall &&
                              readStringVariable(state, "PM2_TX_RENDER_TEXT") != text))
                throw Error("PC-98 text renderer resumed with a different pending call");
            stableText = readStringVariable(state, "PM2_TX_RENDER_TEXT");
        }

        auto offset = std::max<std::int32_t>(
            0, readVariable(state, "PM2_TX_RENDER_OFFSET"));
        if (hostWaitResumeNative_ == nativeName)
            hostWaitResumeNative_.clear();
        // TALKER CHARPUT uses TMVSET/TMVEWT (VSYNCC), not BASIC TIMER1
        // (VSYNC2). An early host continuation is not a timer interrupt.
        if (active && readVariable(state, "PM2_VSYNC_MAIN_REMAINING") > 0) {
            state.yield = true;
            state.repeatOnYield = true;
            state.yieldReason = "PC-98 typewriter character wait";
            return;
        }

        while (static_cast<std::size_t>(offset) < stableText.size()) {
            const auto glyphBytes = talkerGlyphBytes(stableText, static_cast<std::size_t>(offset));
            const auto glyph = std::string_view(stableText).substr(
                static_cast<std::size_t>(offset), glyphBytes);
            const bool kutohten = talkerPunctuation(glyph);
            writeVariable(state, "FLAG_KUTOHTEN", kutohten ? 1 : 0);
            const auto ticks = static_cast<std::int32_t>(
                kutohten
                    ? static_cast<std::uint16_t>(waitTicks << 2U)
                    : waitTicks);
            // CHARPUT sets VSYNCC before raster output, then waits for it.
            writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", ticks);
            writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", ticks > 0 ? 1 : 0);
            appendVisible(glyph);
            offset += static_cast<std::int32_t>(glyphBytes);
            writeVariable(state, "PM2_TX_RENDER_OFFSET", offset);
            writeVariable(state, "PM2_TX_LAST_GLYPH_WAIT_TICKS", ticks);
            writeVariable(state, "PM2_TX_GLYPH_WAIT_COUNT",
                          readVariable(state, "PM2_TX_GLYPH_WAIT_COUNT") + 1);
            if (ticks > 0) {
                state.yield = true;
                state.repeatOnYield = true;
                state.yieldReason = "PC-98 typewriter character wait";
                return;
            }
        }

        writeVariable(state, "PM2_TX_RENDER_ACTIVE", 0);
        writeStringVariable(state, "PM2_TX_RENDER_TEXT", {});
        writeStringVariable(state, "PM2_TX_RENDER_NATIVE", {});
        writeVariable(state, "PM2_TX_RENDER_OFFSET", 0);
        writeVariable(state, "PM2_TX_RENDER_WINDOW", 0);
    };

    // KOSO4/TALKER.ASM::TKTCLR is invoked unconditionally by
    // WIDTEXT.ASM::WID_TEXT_OPEN after TKTSTL.  It clears the *scroll interior*
    // (not the decorated frame), resets the active handle's NOW_CLM/NOW_LIN,
    // and resets CHR_SHOW_CNT.  Previously only an explicit BASIC TXCLR did
    // this: newly reopened windows could retain stale glyphs and cursors.
    const auto clearTextInterior = [this](PmBasicAbiState& state, int type,
                                          bool recordEvent) {
        if (type == 4) return;
        const auto clearX = readVariable(state, textKey("SCROLL_BASE_X", type));
        const auto clearY = readVariable(state, textKey("SCROLL_BASE_Y", type));
        // TEXT_STYLE_01..19 SCRL_SIZE_X/Y from original WIDTEXT.ASM.
        const auto clearWidth = type == 4 ? 78 : std::max(
            1, readVariable(state, textKey("WIDTH", type)) -
                   (type == 12 ? 0 : type >= 16 && type <= 18 ? 6 : 2));
        const auto clearHeight = type == 4 ? 66 : std::max(
            1, readVariable(state, textKey("HEIGHT", type)) -
                   (type >= 16 && type <= 18 ? 22 : 16));
        (void)Pc98VideoWid::clearText(
            video_.legacyWritePage(),
            Pc98ByteRect{Pc98ByteX{static_cast<std::uint32_t>(
                             std::max(0, clearX))},
                         static_cast<std::uint32_t>(std::max(0, clearY)),
                         static_cast<std::uint32_t>(clearWidth),
                         static_cast<std::uint32_t>(clearHeight)},
            std::clamp(readVariable(state,
                                    textKey("BACKGROUND_STYLE", type)), 0, 2));
        writeVariable(state, textKey("CLEAR_ACTIVE", type), 1);
        writeVariable(state, textKey("CLEAR_X", type), clearX);
        writeVariable(state, textKey("CLEAR_Y", type), clearY);
        writeStringVariable(state, textKey("BUFFER", type), {});
        writeStringVariable(state, textKey("PENDING", type), {});
        writeVariable(state, "PM2_TX_SHOW_COUNT", 0);
        writeVariable(state, textKey("TEXT_X", type), clearX);
        writeVariable(state, textKey("TEXT_Y", type), clearY);
        writeVariable(state, textKey("SOURCE_RASTERIZED", type), 1);
        if (recordEvent)
            recordTextEvent(ScriptTextEventKind::WindowClear, state, type);
    };

    nativeApi_.registerFunction("TXLC", [this](PmBasicAbiState& state) {
        if (!validTextWindow(state.ax)) {
            throw Error("TXLC text-window type is outside 1..19");
        }
        // WID_TEXT_LOCATE stores the full face-position WORD. Only 3,
        // 4 and 1 select special geometry; every other WORD takes the
        // ordinary right-side coordinate branch (including 0).
        const auto type = state.ax;
        std::array<std::int32_t, frameFields.size()> loaded{};
        for (std::size_t i = 0; i < frameFields.size(); ++i)
            loaded[i] = readVariable(state, textKey(frameFields[i], type));
        const auto oldX = readVariable(state, textKey("TEXT_X", type));
        const auto oldY = readVariable(state, textKey("TEXT_Y", type));
        const auto baseX = readVariable(state, textKey("SCROLL_BASE_X", type));
        const auto baseY = readVariable(state, textKey("SCROLL_BASE_Y", type));
        updateTextFacePosition(state, type, state.bx, state.cx,
                               static_cast<std::uint16_t>(state.dx));
        for (std::size_t i = 0; i < frameFields.size(); ++i) {
            const auto* field = frameFields[i];
            writeVariable(state, textKey(std::string("RESIDENT_") + field, type),
                readVariable(state, textKey(field, type)));
            writeVariable(state, textKey(field, type), loaded[i]);
        }
        writeVariable(state, textKey("LOCATE_X", type),
                      readVariable(state, textKey("SCROLL_BASE_X", type)));
        writeVariable(state, textKey("LOCATE_Y", type),
                      readVariable(state, textKey("SCROLL_BASE_Y", type)));
        writeVariable(state, textKey("LOCATE_PENDING", type), 1);
        writeVariable(state, textKey("TEXT_X", type), oldX);
        writeVariable(state, textKey("TEXT_Y", type), oldY);
        writeVariable(state, textKey("SCROLL_BASE_X", type), baseX);
        writeVariable(state, textKey("SCROLL_BASE_Y", type), baseY);
    });
    nativeApi_.registerFunction("VTXSIZ", [this](PmBasicAbiState& state) {
        if (state.ax < 0 || state.ax > 3) {
            throw Error("VTXSIZ mode is outside 0..3");
        }
        writeVariable(state, "PM2_TX_GLYPH_SIZE", state.ax);
    });
    nativeApi_.registerFunction("VTXCOL", [this, currentTextWindow](PmBasicAbiState& state) {
        if (state.ax < 0 || state.ax > 15) {
            throw Error("VTXCOL color is outside 0..15");
        }
        const auto type = currentTextWindow(state);
        writeVariable(state, textKey("GLYPH_COLOR", type), state.ax);
    });
    nativeApi_.registerFunction("TXTSZ", [this](PmBasicAbiState& state) {
        // BBCTOOL.ASM::BBC_TXTSZ indexes TEXTSIZTBL, independently from
        // TALKER.ASM::CHAR_STYLE_SET / VTXSIZ glyph metrics.
        static constexpr std::array<std::int32_t, 5> capacities{
            65500, 32000, 16000, 8000, 4000,
        };
        if (state.ax < 0 || state.ax >= static_cast<std::int32_t>(capacities.size())) {
            throw Error("TXTSZ mode is outside 0..4");
        }
        writeVariable(state, "PM2_TX_BUFFER_SIZE_MODE", state.ax);
        writeVariable(state, "PM2_TX_BUFFER_CAPACITY",
                      capacities[static_cast<std::size_t>(state.ax)]);
    });
    nativeApi_.registerFunction("TXSLCT", [this, activateTextStyle, loadWindowStyle](PmBasicAbiState& state) {
        const auto type = state.ax;
        if (!validTextWindow(type)) {
            throw Error("TXSLCT text-window type is outside 1..19");
        }
        // BBCTOOL3 passes AX as DX to WID_TEXT_STRIME.  That routine only
        // selects the window/text style tables; it does not ask for or return
        // a menu choice (SLCT/SLCTX own that separate input ABI).
        writeVariable(state, "PM2_TX_CURRENT", type);
        if (type == 4) return; // CHECK_MACHINE_SKIP on PC-98.
        loadWindowStyle(state, type);
        activateTextStyle(state, type);
        // TALKER.ASM::TKTSTL copies the style's character parameters.
        writeVariable(state, "PM2_TX_GLYPH_SIZE", 0);
        writeVariable(state, textKey("GLYPH_COLOR", type),
                      kTextCharacterColors[static_cast<std::size_t>(type)]);
        writeVariable(state, textKey("BACKGROUND_STYLE", type),
                      kTextBackgroundColors[static_cast<std::size_t>(type)]);
        writeVariable(state, "PM2_TX_SHOW_COUNT", 0);
    });
    nativeApi_.registerFunction("TXSYU", [this](PmBasicAbiState& state) {
        const auto guardian = state.ax;
        if (guardian < 0 || guardian > 9) {
            throw Error("TXSYU guardian-star index is outside 0..9");
        }
        writeVariable(state, "PM2_TX_GUARDIAN_STAR", guardian);
        writeVariable(state, "PM2_TX_GUARDIAN_ICON_COUNT",
                      readVariable(state, "PM2_TX_GUARDIAN_ICON_COUNT") + 1);
        // PT_FACE_SYUGO builds F1(87+guardian), then follows the same
        // BNK_FACE/FILE_INIT/C1PATLDA/PTX path as an ordinary TXFACE.
        // PT_FACE_SYUGO calls DECSTR before copying the last two bytes.
        publishUnitDecimalBuffer(state, guardian + 87, true);
        (void)loadGeneratedFace(state,
                                std::string("F1") + std::to_string(guardian + 87));
        const auto type = readVariable(state, "PM2_TX_CURRENT");
        recordTextEvent(ScriptTextEventKind::GuardianStarIcon, state,
                        validTextWindow(type) ? type : 0);
    });

    nativeApi_.registerFunction("TXOPEN", [this, clearTextInterior, activateTextStyle, loadWindowStyle](PmBasicAbiState& state) {
        const auto type = state.ax;
        if (!validTextWindow(type)) {
            throw Error("TXOPEN text-window type is outside 1..19");
        }
        // WIDTEXT.ASM:346-351: PC-98 debug WID 4 returns before VRAM setup.
        writeVariable(state, "PM2_TX_CURRENT", type);
        if (type == 4) return;
        loadWindowStyle(state, type);
        patternDrawTarget_ = false;
        writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
        writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
        // WID_TEXT_OPEN establishes a new saved/window surface. Any prior
        // TXFACE layer is therefore no longer presented until this window
        // explicitly calls TXFACE again.
        if (face_.active) {
            clearFace(state);
        }
        // WID_TEXT_OPEN (WIDTEXT.ASM:346-363) captures the current VRAM;
        // it does not implicitly close/restore an earlier window.
        writeVariable(state, textKey("OPEN", type), 1);
        writeVariable(state, textKey("SOURCE_RASTERIZED", type), 0);
        writeVariable(state, textKey("CLEAR_ACTIVE", type), 0);
        writeStringVariable(state, textKey("BUFFER", type), {});
        writeStringVariable(state, textKey("PENDING", type), {});
        writeVariable(state, "PM2_TX_SHOW_COUNT", 0);
        captureTextWindowBackup(state, type);
        drawTextWindowFrame(state, type);
        drawTextFaceFrame(state, type);
        // Original WID_TEXT_OPEN: TKTSTL, then TKTCLR.  The clear must run
        // *after* the background capture and decorated frame rasterization.
        activateTextStyle(state, type);
        writeVariable(state, "PM2_TX_GLYPH_SIZE", 0);
        writeVariable(state, textKey("GLYPH_COLOR", type),
                      kTextCharacterColors[static_cast<std::size_t>(type)]);
        writeVariable(state, textKey("BACKGROUND_STYLE", type),
                      kTextBackgroundColors[static_cast<std::size_t>(type)]);
        clearTextInterior(state, type, false);
        recordTextEvent(ScriptTextEventKind::WindowOpen, state, type);
    });
    nativeApi_.registerFunction("TXCLOSE", [this, loadWindowStyle](PmBasicAbiState& state) {
        const auto type = state.ax;
        if (!validTextWindow(type)) {
            throw Error("TXCLOSE text-window type is outside 1..19");
        }
        // WID_TEXT_CLOSE writes WIDTEXT_TYPE before restoring the saved VRAM
        // area, so the logical current type remains the closed type.
        writeVariable(state, "PM2_TX_CURRENT", type);
        if (type == 4) return;
        loadWindowStyle(state, type);
        patternDrawTarget_ = false;
        writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
        writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
        writeVariable(state, textKey("OPEN", type), 0);
        writeVariable(state, textKey("CLEAR_ACTIVE", type), 0);
        restoreTextWindowBackup(state, type);
        writeVariable(state, textKey("SOURCE_RASTERIZED", type), 0);
        if (face_.active && face_.windowType == type) {
            // WIDAREA_RESTOR restores the saved face rectangle for WIDs
            // that have a face backup; retail WIDs using TXFACE are in
            // that set. Clearing the logical layer makes the next frame
            // match that restored VRAM instead of retaining a stale overlay.
            clearFace(state);
        }
        recordTextEvent(ScriptTextEventKind::WindowClose, state, type);
    });
    nativeApi_.registerFunction("TXFACE", [this](PmBasicAbiState& state) {
        (void)loadFace(state);
    });

    const auto loadFaceAt = [this](PmBasicAbiState& state,
                                   std::string_view resource,
                                   std::int32_t destinationXBytes,
                                   std::int32_t destinationY) {
        const auto oldType = readVariable(state, "PM2_TX_CURRENT");
        const auto type = validTextWindow(oldType) ? oldType : 1;
        if (type != oldType) writeVariable(state, "PM2_TX_CURRENT", type);
        const auto xKey = textKey("FACE_X", type);
        const auto yKey = textKey("FACE_Y", type);
        const auto oldX = readVariable(state, xKey);
        const auto oldY = readVariable(state, yKey);
        // WID_TEXT_ONLY_FACE / WID_TEXT_ONLY_FACEGIRL (WIDTEXT 786–837):
        // AX/BX specify the FRM01 origin, not the portrait origin.
        // The independent face frame is unconditional, even for a text
        // window with WINDOW_F_BAK=0 (e.g. SSEV022 WID 7).
        writeVariable(state, xKey, destinationXBytes + 1);
        writeVariable(state, yKey, destinationY + 8);
        bool loaded = false;
        try {
            drawTextFaceFrame(state, type, 1);
            publishUnitDecimalBuffer(state, 1, true);
            loaded = loadGeneratedFace(state, std::string(resource));
        } catch (...) {
            writeVariable(state, xKey, oldX);
            writeVariable(state, yKey, oldY);
            if (type != oldType) writeVariable(state, "PM2_TX_CURRENT", oldType);
            throw;
        }
        writeVariable(state, xKey, oldX);
        writeVariable(state, yKey, oldY);
        if (type != oldType) writeVariable(state, "PM2_TX_CURRENT", oldType);
        return loaded;
    };

    const auto refreshDaughterFace = [this](PmBasicAbiState& state, int expression) {
        // WIDFACE.ASM:44 reloads WD_GIRL_AGE from P_NENREI each call.
        const auto age = runtime_.numericVariables().contains("P_NENREI")
            ? readVariable(state, "P_NENREI") : 10;
        writeVariable(state, "PM2_WD_GIRL_AGE", age);
        const bool young = static_cast<std::uint16_t>(age) <= 13U;
        // PT_FACE_GIRL_FLNM uses ADD AL,'A', not a range-checked enum.
        auto filename = std::string(young ? "FACE10" : "FACE14");
        const auto faceByte = static_cast<std::uint8_t>(expression + 'A');
        if (faceByte != 0) filename.push_back(static_cast<char>(faceByte));
        // PT_FACE_GIRL_FLNM patches the same literal buffer as PIC(14),
        // but neither TXGIRL nor TXF(6) publishes REG_SI.
        if (state.callOrigin == PmBasicAbiCallOrigin::Source && state.writeStringVariable)
            state.writeStringVariable(young ? "__PM2_FACE10_FILENAME" : "__PM2_FACE14_FILENAME",
                                      filename);
        return filename + ".PT1";
    };
    const auto loadDaughterFace = [this, refreshDaughterFace](PmBasicAbiState& state) {
        const auto expression = state.ax;
        const auto resource = refreshDaughterFace(state, expression);
        const auto age = readVariable(state, "PM2_WD_GIRL_AGE");

        // WID_TEXT_FACEGIRL ultimately enters the same WIDFACE/PT_FACE path as
        // TXFACE. Feed the generated resource name through that existing path
        // so PT1 decode, mask/palette handling, clipping and face replacement
        // remain single-sourced.
        const auto loaded = loadGeneratedFace(state, resource);

        writeVariable(state, "PM2_TXGIRL_EXPRESSION", expression);
        writeVariable(state, "PM2_TXGIRL_AGE", age);
        writeStringVariable(state, "PM2_TXGIRL_RESOURCE", resource);
        writeVariable(state, "PM2_TXGIRL_LOADED", loaded ? 1 : 0);
    };
    nativeApi_.registerFunction("TXGIRL", loadDaughterFace);
    nativeApi_.registerFunction("TXGIRK", loadDaughterFace);
    nativeApi_.registerFunction("TXF", [this, loadFaceAt, refreshDaughterFace](PmBasicAbiState& state) {
        const auto function = static_cast<std::uint8_t>(state.ax);
        // BBCTOOL3 TXF dispatches on AL, with no REG writes except SI for 9.
        if (function < 1 || function > 12) return;
        writeVariable(state, "PM2_TX_LAST_FUNCTION", function);
        switch (function) {
        case 1:
            writeVariable(state, "PM2_TX_BACK_FLAG", state.bx);
            break;
        case 2: {
            // TXF_02F calls MUSWAT but does not publish its CPU registers.
            // Share the release polling and keep the source call pending.
            auto scratch = state;
            scratch.callOrigin = PmBasicAbiCallOrigin::HostGenerated;
            (void)nativeApi_.invoke("MUSWAT", scratch);
            state.yield = scratch.yield;
            state.repeatOnYield = scratch.repeatOnYield;
            state.yieldReason = scratch.yieldReason;
            writeVariable(state, "PM2_TX_WAIT", state.yield ? 1 : 0);
            if (!state.yield && hostWaitResumeNative_ == "TXF")
                hostWaitResumeNative_.clear();
            break;
        }
        case 3:
            // TXF(3) -> RANDAM_STR -> TMVRND -> CMDRDI, even midway through
            // the 200-byte table (BBCTOOL3.ASM:460-463).
            retailRng_.start(readRetailRandomSeed());
            writeVariable(state, "PM2_TX_RANDOMIZED", 1);
            break;
        case 4: {
            const bool sourceBuffer =
                state.callOrigin == PmBasicAbiCallOrigin::Source &&
                state.readGuestString;
            const auto stringAddress = static_cast<std::uint16_t>(state.bx);
            auto text = sourceBuffer
                            ? state.readGuestString(stringAddress)
                            : (state.stringArguments.empty()
                                   ? readStringVariable(state, "SI")
                                   : state.stringArguments.front());
            const auto widthBits = static_cast<std::uint16_t>(state.cx);
            const auto maxLength = widthBits < 0x8000U
                                       ? static_cast<std::int32_t>(widthBits)
                                       : static_cast<std::int32_t>(widthBits) -
                                             0x10000;
            text = kanjiTextCompact(std::move(text), maxLength);
            if (sourceBuffer && state.writeGuestString) {
                // KANJITUME mutates DS:[SI] in place. For a source CALL the
                // string argument is the BX far-pointer's guest buffer.
                state.writeGuestString(stringAddress, text);
            }
            writeStringVariable(state, "PM2_TX_COMPACTED", std::move(text));
            break;
        }
        case 5: {
            const auto resource = state.callOrigin == PmBasicAbiCallOrigin::Source &&
                                  state.readGuestString
                ? state.readGuestString(static_cast<std::uint16_t>(state.si))
                : (state.stringArguments.empty() ? readStringVariable(state, "SI")
                                                 : state.stringArguments.front());
            auto scratch = state;
            const auto loaded = loadFaceAt(scratch, resource, state.bx, state.cx);
            writeVariable(state, "PM2_TX_FACE_LOADED", loaded ? 1 : 0);
            writeStringVariable(state, "PM2_TX_FACE_RESOURCE", resource);
            break;
        }
        case 6: {
            const auto resource = refreshDaughterFace(state, state.bx);
            auto scratch = state;
            const auto loaded = loadFaceAt(scratch, resource, state.cx, state.dx);
            writeVariable(state, "PM2_TX_FACE_LOADED", loaded ? 1 : 0);
            writeVariable(state, "PM2_TX_FACE_EXPRESSION", state.bx);
            writeStringVariable(state, "PM2_TX_FACE_RESOURCE", resource);
            break;
        }
        case 7:
        {
            const auto timer = static_cast<std::uint16_t>(state.bx);
            writeVariable(state, "PM2_TX_TIMER", timer);
            writeVariable(state, "PM2_TX_PAC", timer);
            writeVariable(state, "FLAG_TIMER1", timer != 0U ? 1 : 0);
            writeVariable(state, "WAIT_TIMER1", timer);
            break;
        }
        case 8: {
            const auto guardian = state.bx;
            const auto frameX = state.cx;
            const auto frameY = state.dx;
            // PT_FACE_SYUGO adds 87 in DX and copies the final two DECSTR
            // digits to F1xx. It does not reject an out-of-range selector.
            const auto decimal = static_cast<std::uint16_t>(guardian + 87);
            auto suffix = std::to_string(decimal % 100U);
            if (suffix.size() == 1U) suffix.insert(suffix.begin(), '0');

            // BBCTOOL3.ASM TXF_08F calls WID_TEXT_ONLY_FACESYUGO with
            // DX=guardian, AX=frame byte-X and BX=frame Y. That routine draws
            // FRM02 first, then the guardian portrait at (+1 byte,+8 lines).
            // Reuse the type-11 frame/portrait path while keeping the caller's
            // current window and its configured face origin unchanged.
            constexpr int guardianWindow = 11;
            const auto oldCurrent = readVariable(state, "PM2_TX_CURRENT");
            const auto oldFaceX =
                readVariable(state, textKey("FACE_X", guardianWindow));
            const auto oldFaceY =
                readVariable(state, textKey("FACE_Y", guardianWindow));
            const auto oldAx = state.ax;
            const auto oldBx = state.bx;
            const auto oldCx = state.cx;
            const auto oldDx = state.dx;
            const auto oldSi = state.si;
            const auto oldDi = state.di;
            const auto restoreCallState = [&]() {
                writeVariable(state, "PM2_TX_CURRENT", oldCurrent);
                writeVariable(state, textKey("FACE_X", guardianWindow), oldFaceX);
                writeVariable(state, textKey("FACE_Y", guardianWindow), oldFaceY);
                state.ax = oldAx;
                state.bx = oldBx;
                state.cx = oldCx;
                state.dx = oldDx;
                state.si = oldSi;
                state.di = oldDi;
            };

            writeVariable(state, "PM2_TX_GUARDIAN_FACE", guardian);
            writeVariable(state, "PM2_TX_GUARDIAN_X", frameX);
            writeVariable(state, "PM2_TX_GUARDIAN_Y", frameY);
            writeVariable(state, "PM2_TX_CURRENT", guardianWindow);
            writeVariable(state, textKey("FACE_X", guardianWindow), frameX + 1);
            writeVariable(state, textKey("FACE_Y", guardianWindow), frameY + 8);
            try {
                drawTextFaceFrame(state, guardianWindow, 2);
                publishUnitDecimalBuffer(state, decimal, true);
                (void)loadGeneratedFace(state, std::string("F1") + suffix);
            } catch (...) {
                restoreCallState();
                throw;
            }
            restoreCallState();
            break;
        }
        case 9: {
            publishUnitDecimalBuffer(state, state.bx, false);
            const auto value = formatPc98FullWidthDecimal(
                state.callOrigin == PmBasicAbiCallOrigin::Source
                    ? static_cast<std::uint16_t>(state.bx) : state.bx);
            // BBCTOOL3.ASM: TXF_09F -> UNIT_S_POINT -> STR_BUFF,
            // then REG_SI points to that same global buffer.
            writeStringVariable(state, "__PM2_STR_BUFF", value);
            writeStringVariable(state, "PM2_TX_POINT_STRING", value);
            if (state.setStringPointer) {
                state.setStringPointer("SI", "__PM2_STR_BUFF", 0);
                if (state.readVariable) state.si = state.readVariable("SI");
            }
            state.stringArguments = {value};
            break;
        }
        case 10:
            writeVariable(state, "PM2_TX_MODE", 2);
            writeVariable(state, "PM2_TX_PAC", 2);
            writeVariable(state, "PM2_TX_TIMER", 2);
            writeVariable(state, "FLAG_TIMER1", 1);
            writeVariable(state, "WAIT_TIMER1", 2);
            break;
        case 11:
        case 12:
            writeVariable(state, "PM2_TX_MODE", 0);
            writeVariable(state, "PM2_TX_PAC", 0);
            writeVariable(state, "PM2_TX_TIMER", 0);
            writeVariable(state, "FLAG_TIMER1", 0);
            writeVariable(state, "WAIT_TIMER1", 0);
            break;
        default:
            break; // Unmatched AL returns from BBCTOOL3 without action.
        }
    });
    // BBCTOOL3 TXT/TXA differ only in the guest pointer register. A literal
    // is bound into USERSTRING/REG_SI by BBCOMPIL, not into REG_AX. Empty
    // pointed-to strings are valid: never resurrect a previous mirror.
    const auto nativeText = [](const PmBasicAbiState& state, bool addressInAx) {
        if (state.callOrigin == PmBasicAbiCallOrigin::Source) {
            if (!state.readGuestString)
                throw Error("TXT/TXA requires guest string memory");
            return state.readGuestString(static_cast<std::uint16_t>(
                addressInAx ? state.ax : state.si));
        }
        if (!state.stringArguments.empty()) return state.stringArguments.front();
        return state.readStringVariable
            ? state.readStringVariable(addressInAx ? "AX" : "SI")
            : std::string{};
    };
    nativeApi_.registerFunction("TXT", [appendText, nativeText](PmBasicAbiState& state) {
        appendText(state, nativeText(state, false), "TXT");
    });
    nativeApi_.registerFunction("TXA", [appendText, nativeText](PmBasicAbiState& state) {
        appendText(state, nativeText(state, true), "TXA");
    });

    // UNITSTR.ASM UNIT_S_GOLD/POINT/S2KETA all write the *same*
    // KS2TBL.ASM STR_BUFF before WID_TEXT_PRINT. The returned REG_SI
    // remains unchanged for these three printing natives.
    const auto printViaSharedStrBuff =
        [this, appendText](PmBasicAbiState& state, std::string value,
                           const char* sourceNative) {
            // S2KETA edits STR_VAL_BUFF, retaining DECSTR's five raw
            // digits in BUFFER. GOLD and POINT trim BUFFER in place.
            publishUnitDecimalBuffer(state, state.ax,
                                     std::string_view(sourceNative) == "TXS2KETA");
            if (state.callOrigin == PmBasicAbiCallOrigin::Source) {
                const auto word = static_cast<std::uint16_t>(state.ax);
                if (std::string_view(sourceNative) == "TXGOLD") {
                    // UNIT_S_GOLD concatenates UNS02 (fullwidth G) into
                    // STR_VAL_BUFF before converting the decimal digits.
                    writeStringVariable(state, "__PM2_STR_VAL_BUFF",
                                        asm98::valstr(word) + "\x82\x66");
                } else if (std::string_view(sourceNative) == "TXS2KETA") {
                    writeStringVariable(state, "__PM2_STR_VAL_BUFF", value);
                }
            }
            writeStringVariable(state, "__PM2_STR_BUFF", value);
            appendText(state, value, sourceNative);
        };
    const auto unitValue = [](const PmBasicAbiState& state) -> std::int32_t {
        return state.callOrigin == PmBasicAbiCallOrigin::Source
            ? static_cast<std::uint16_t>(state.ax) : state.ax;
    };
    nativeApi_.registerFunction("TXPOINT", [printViaSharedStrBuff, unitValue](PmBasicAbiState& state) {
        printViaSharedStrBuff(state, formatPc98FullWidthDecimal(unitValue(state)), "TXPOINT");
    });
    nativeApi_.registerFunction("TXGOLD", [printViaSharedStrBuff, unitValue](PmBasicAbiState& state) {
        printViaSharedStrBuff(state, formatPc98FullWidthDecimal(unitValue(state), true), "TXGOLD");
    });
    nativeApi_.registerFunction("TXS2KETA", [printViaSharedStrBuff](PmBasicAbiState& state) {
        if (state.callOrigin == PmBasicAbiCallOrigin::Source) {
            // UNIT_S_S2KETA_G: three integral columns, two decimal digits.
            auto text = std::string(asm98::decstr(static_cast<std::uint16_t>(state.ax)).data());
            for (std::size_t i = 0; i < 2U && text[i] == '0'; ++i) text[i] = ' ';
            text.insert(3U, 1U, '.');
            printViaSharedStrBuff(state, std::move(text), "TXS2KETA");
        } else {
            printViaSharedStrBuff(state, fixedTwoDecimal(state.ax), "TXS2KETA");
        }
    });
    nativeApi_.registerFunction("TXCLR", [currentTextWindow, clearTextInterior](PmBasicAbiState& state) {
        clearTextInterior(state, currentTextWindow(state), true);
    });
    nativeApi_.registerFunction("TXLF", [this, currentTextWindow](PmBasicAbiState& state) {
        const auto type = currentTextWindow(state);
        if (type == 4) return;
        const auto bufferKey = textKey("BUFFER", type);
        const auto pendingKey = textKey("PENDING", type);
        const auto line = readStringVariable(state, pendingKey);
        rasterizeTextLine(state, type, {});
        writeStringVariable(state, bufferKey,
                            readStringVariable(state, bufferKey) + "\r\n");
        writeStringVariable(state, pendingKey, {});
        recordTextEvent(ScriptTextEventKind::WindowLine, state, type, line);
    });
    nativeApi_.registerFunction("TXPAUSE", [this](PmBasicAbiState& state) {
        const auto type = readVariable(state, "PM2_TX_CURRENT");
        if (type == 4) return;
        if (!closeMushaDirectionPanel(state)) return;
        const bool demoMode = readVariable(state, "WIDTDEMO") == 55;
        const auto demoWaitTicks = static_cast<std::uint16_t>(
            readVariable(state, "WIDTDEMOWAIT"));
        if (demoMode && interactive_ && demoWaitTicks > 0) {
            if (!state.retryingPendingCall) {
                writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", demoWaitTicks);
                writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 1);
            }
            if (readVariable(state, "PM2_VSYNC_MAIN_REMAINING") > 0) {
                state.yield = true;
                state.yieldReason = "PC-98 demo V-SYNC wait";
                state.repeatOnYield = true;
                return;
            }
        }
        if (interactive_ && !demoMode && hostWaitResumeNative_ != "TXPAUSE") {
            // MSWWAT reads MUSWRD, which masks an unchanged held button
            // until the shared mouse delay expires.
            const auto buttons = hostInput_.readDelayedMouseButtons();
            if (!buttons.leftDown && !buttons.rightDown) {
                state.yield = true;
                state.yieldReason = "TXPAUSE user acknowledgement";
                state.repeatOnYield = true;
                return;
            }
        }
        if (hostWaitResumeNative_ == "TXPAUSE") {
            hostWaitResumeNative_.clear();
        }
        if (demoMode) {
            writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", 0);
            writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 0);
        }
        writeVariable(state, "PM2_TX_PAUSE_COUNT",
                      readVariable(state, "PM2_TX_PAUSE_COUNT") + 1);
        if (demoMode) {
            // WID_TEXT_PAUSE routes demo mode through TMVWAT(WIDTDEMOWAIT).
            // Interactive sessions resume this native after the requested
            // source V-SYNC ticks; headless sessions record the duration and
            // continue deterministically.
            writeVariable(state, "PM2_TX_DEMO_WAIT_COUNT",
                          readVariable(state, "PM2_TX_DEMO_WAIT_COUNT") + 1);
            writeVariable(state, "PM2_TX_DEMO_WAIT_TICKS",
                          readVariable(state, "PM2_TX_DEMO_WAIT_TICKS") +
                              demoWaitTicks);
        }
        recordTextEvent(ScriptTextEventKind::Pause, state, type);
    });
}

} // namespace pm2
