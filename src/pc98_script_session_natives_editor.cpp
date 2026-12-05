#include "pc98_script_session_shared.hpp"
#include "pm2/pc98_disk_raster.hpp"
#include <iomanip>

namespace pm2 {

void Pc98ScriptSession::registerNativesEditor() {
    const auto readParentEditorText = [this](const PmBasicAbiState&) {
        const auto address = guestBuffers_.visualTextAddress();
        const auto text = parentVisualTextAt(address.segment, address.offset);
        if (!text) {
            throw Error("PC-98 editor parent visual-text buffer is unmapped or unterminated");
        }
        return *text;
    };
    const auto syncParentEditorTextMirrors = [this, readParentEditorText](
                                                 PmBasicAbiState& state) {
        auto text = readParentEditorText(state);
        writeStringVariable(state, "PM2_EDTX_TEXT", text);
        writeStringVariable(state, "PM2_PARC_MAPPED_VISUAL_TEXT", text);
        writeVariable(state, "PM2_PARC_VISUAL_BUFFER_LENGTH",
                      static_cast<std::int32_t>(text.size()));
        return text;
    };
    const auto syncParentVisualTextMirror = [this, readParentEditorText](
                                                PmBasicAbiState& state) {
        const auto text = readParentEditorText(state);
        writeStringVariable(state, "PM2_PARC_MAPPED_VISUAL_TEXT", text);
        writeVariable(state, "PM2_PARC_VISUAL_BUFFER_LENGTH",
                      static_cast<std::int32_t>(text.size()));
    };
    const auto recordEditorText = [this, syncParentEditorTextMirrors](
                                      PmBasicAbiState& state,
                                      std::string_view fragment) {
        // The parent VISUALTXTOFS cursor can predate a host-side editor
        // transform. Appends therefore rebuild text mirrors from the actual
        // source buffer instead of concatenating at the previous string end.
        static_cast<void>(syncParentEditorTextMirrors(state));
        writeStringVariable(state, "PM2_EDTX_OUTPUT", std::string(fragment));
    };
    const auto appendEditorText = [this, recordEditorText](
                                      PmBasicAbiState& state,
                                      std::string_view fragment) {
        // EDTX(3/6/7/8) reach BBTX2STR in the retail dispatcher. Keep the
        // source WORD terminator and VISUALTXTOFS cursor in the parent-owned
        // TEXTBUF backing while retaining the higher-level editor mirror.
        guestBuffers_.appendVisualTextString(fragment);
        recordEditorText(state, fragment);
    };
    const auto transformParentEditorText = [this, readParentEditorText,
                                            syncParentEditorTextMirrors](
                                                PmBasicAbiState& state,
                                                Pc98EndingEditorMode mode) {
        const auto widthWord = static_cast<std::uint16_t>(state.cx);
        const auto signedWidth = widthWord < 0x8000U
                                     ? static_cast<std::int32_t>(widthWord)
                                     : static_cast<std::int32_t>(widthWord) - 0x10000;
        const auto effectiveWidth = std::clamp(signedWidth, 2, 80);
        const auto source = readParentEditorText(state);
        if (source.size() > 8190U) {
            throw Error("PC-98 editor input exceeds the 8190-byte work-pointer separation limit");
        }

        std::string transformed;
        try {
            transformed = transformPc98EndingEditorText(source, widthWord, mode);
        } catch (const std::invalid_argument& error) {
            throw Error(std::string("PC-98 editor transform rejected its input: ") +
                        error.what());
        }
        try {
            guestBuffers_.copyEditorWorkToVisualText(transformed);
        } catch (const std::invalid_argument& error) {
            throw Error(std::string("PC-98 editor work copy rejected its output: ") +
                        error.what());
        }
        writeVariable(state, "PM2_EDTX_COLUMNS", effectiveWidth);
        if (mode == Pc98EndingEditorMode::Center) {
            writeVariable(state, "PM2_ENDING_CENTER_COLUMNS", effectiveWidth);
        } else {
            writeVariable(state, "PM2_ENDING_RIGHTCUT_COLUMNS", effectiveWidth);
        }
        static_cast<void>(syncParentEditorTextMirrors(state));
        writeVariable(state, "PM2_ENDING_EDITOR_BYTES_TRANSFORMED", 1);
        return effectiveWidth;
    };
    nativeApi_.registerFunction("EDTX", [this, appendEditorText,
                                          recordEditorText,
                                          syncParentEditorTextMirrors](PmBasicAbiState& state) {
        // BBCTOOL.ASM BBC_EDTX compares AL, not the entire REG_AX.
        const auto function = static_cast<std::uint8_t>(state.ax);
        if (function < 1U || function > 8U) return;
        const auto word = static_cast<std::uint16_t>(state.bx);
        const auto publishDecimal = [&state](const std::string& value) {
            if (state.callOrigin == PmBasicAbiCallOrigin::Source && state.writeStringVariable)
                state.writeStringVariable("__PM2_VALSTR", value);
        };
        writeVariable(state, "PM2_EDTX_LAST_FUNCTION", function);
        writeVariable(state, "PM2_EDTX_ARG1", state.bx);
        writeVariable(state, "PM2_EDTX_ARG2", state.cx);
        writeVariable(state, "PM2_EDTX_ARG3", state.dx);
        writeStringVariable(state, "PM2_EDTX_OUTPUT", {});

        switch (function) {
        case 1: // EDTTEXT reset/start.
            guestBuffers_.resetVisualText();
            writeVariable(state, "PM2_ENDING_EDITOR_BYTES_TRANSFORMED", 0);
            writeStringVariable(state, "PM2_PARC_MAPPED_VISUAL_TEXT", {});
            writeVariable(state, "PM2_PARC_VISUAL_BUFFER_LENGTH", 0);
            writeVariable(state, "PM2_EDTX_ACTIVE", 1);
            writeVariable(state, "PM2_EDTX_MODE", 1);
            writeVariable(state, "PM2_EDTX_HEIGHT_HALF_LINES", 0);
            writeVariable(state, "PM2_ENDING_CENTER_COLUMNS", 0);
            writeVariable(state, "PM2_ENDING_RIGHTCUT_COLUMNS", 0);
            writeStringVariable(state, "PM2_EDTX_TEXT", {});
            break;
        case 2: { // BBTX2BUF: copy source text bytes through its control codes.
            const auto source = state.stringArguments.empty()
                                    ? readStringVariable(state, "PM2_VISUAL_TEXT")
                                    : state.stringArguments.front();
            const auto generated = guestBuffers_.appendVisualTextBuffer(
                source, readStringVariable(state, "NAME_FIRST"),
                readStringVariable(state, "NAME_FAMILY"));
            recordEditorText(state, generated);
            break;
        }
        case 3: { // Insert a source string into the editor stream.
            // BBTX2STR reads DS:SI, loaded from REG_BX by BBC_EDTX.
            const auto text = state.callOrigin == PmBasicAbiCallOrigin::Source && state.readGuestString
                                  ? state.readGuestString(word)
                                  : (state.stringArguments.empty()
                                         ? readStringVariable(state, "BX")
                                         : state.stringArguments.front());
            appendEditorText(state, text);
            break;
        }
        case 4: { // BBTX2VAL -> UNIT_S_POINT (unsigned DECSTR) -> BBTX2STR.
            publishDecimal(asm98::decimalBufferWrites(word, asm98::DecimalBufferMode::Compact));
            const auto text = formatPc98FullWidthDecimal(word);
            writeStringVariable(state, "__PM2_STR_BUFF", text);
            appendEditorText(state, text);
            break;
        }
        case 5: { // Finalize and return the source editor's line count in DX.
            const auto text = syncParentEditorTextMirrors(state);
            const auto lineCount = countPc98EndingEditorLines(text);
            state.dx = static_cast<std::int32_t>(lineCount);
            writeVariable(state, "PM2_EDTX_LINE_COUNT", state.dx);
            writeVariable(state, "PM2_EDTX_HEIGHT_HALF_LINES", state.dx * 2);
            writeVariable(state, "PM2_EDTX_ACTIVE", 0);
            writeVariable(state, "PM2_EDTX_MODE", 5);
            break;
        }
        case 6: { // UNIT_S_S2KETA edits STR_VAL_BUFF, not decimal BUFFER.
            const auto raw = std::string(asm98::decstr(word).data());
            publishDecimal(asm98::decimalBufferWrites(word, asm98::DecimalBufferMode::Raw));
            auto text = raw;
            for (std::size_t i = 0; i < 2U && text[i] == '0'; ++i)
                text[i] = ' ';
            text.insert(3U, 1U, '.');
            if (state.callOrigin == PmBasicAbiCallOrigin::Source)
                writeStringVariable(state, "__PM2_STR_VAL_BUFF", text);
            writeStringVariable(state, "__PM2_STR_BUFF", text);
            appendEditorText(state, text);
            break;
        }
        case 7: { // BBTX2VFIX: DECSTR, STRZTS, INC SI (exactly four bytes).
            auto text = std::string(asm98::decstr(word).data());
            for (std::size_t i = 0; i < 4U && text[i] == '0'; ++i)
                text[i] = ' ';
            publishDecimal(asm98::decimalBufferWrites(word, asm98::DecimalBufferMode::Spaced));
            appendEditorText(state, text.substr(1));
            break;
        }
        case 8: { // SIGSTR/STRSPL; unsigned comparison with 10 for conversion.
            publishDecimal(asm98::decimalBufferWrites(word, asm98::DecimalBufferMode::SignedCompact));
            const auto text = variableSourceInteger(pc98SignedWordProjection(word));
            if (word < 10U) writeStringVariable(state, "__PM2_STR_BUFF", text);
            appendEditorText(state, text);
            break;
        }
        default: break;
        }
    });
    nativeApi_.registerFunction("__PM2_RAW_VISUAL",
                                [this, recordEditorText,
                                 syncParentVisualTextMirror](PmBasicAbiState& state) {
        if (state.stringArguments.size() != 1U)
            throw Error("missing raw BBTX2BUF source block");
        const auto text = guestBuffers_.appendVisualTextBuffer(
            state.stringArguments.front(), readStringVariable(state, "NAME_FIRST"),
            readStringVariable(state, "NAME_FAMILY"));
        writeVariable(state, "PM2_VISUAL_CAPTURE_ACTIVE", 0);
        writeStringVariable(state, "PM2_VISUAL_TEXT", text);
        writeStringVariable(state, "PM2_VISUAL_SOURCE_SCRIPT", state.sourceScript);
        writeVariable(state, "PM2_VISUAL_SOURCE_LINE", static_cast<std::int32_t>(state.sourceLine));
        if (readVariable(state, "PM2_EDTX_ACTIVE") != 0)
            recordEditorText(state, text);
        else
            syncParentVisualTextMirror(state);
        recordTextEvent(ScriptTextEventKind::VisualText, state, 0, text);
    });
    nativeApi_.registerFunction("__PM2_VISUAL_TEXT",
                                [this, appendEditorText,
                                 syncParentVisualTextMirror](PmBasicAbiState& state) {
        const auto text = state.stringArguments.empty()
                              ? readStringVariable(state, "PM2_VISUAL_TEXT")
                              : state.stringArguments.front();
        if (readVariable(state, "PM2_EDTX_ACTIVE") != 0) {
            appendEditorText(state, text);
        } else {
            // The PM-BASIC @G capture path has already expanded its source
            // controls and names. Preserve that text in the same parent
            // TEXTBUF that PARC(3,1) exposes, even when no EDTX editor stream
            // is active.
            guestBuffers_.appendVisualTextString(text);
            syncParentVisualTextMirror(state);
        }
        recordTextEvent(ScriptTextEventKind::VisualText, state, 0, text);
    });

    nativeApi_.registerFunction("XDBG", [this](PmBasicAbiState& state) {
        const auto sourceSelector = state.ax;
        const auto selector = static_cast<std::uint8_t>(sourceSelector);
        writeVariable(state, "PM2_XDBG_LAST_SELECTOR", sourceSelector);
        // KOSO/BBCTOOL3.ASM:2559-2695. XDEMO_1N/2N update all seven
        // independent demo flags; the three selector wait counters are set
        // only on entry into demo mode. Dispatch compares AL, and selectors
        // 1/2/6/7 leave REG_AX untouched (DEBUG_PALET and DEBUG_KEYBORD are
        // both EQU 0 in this retail source).
        if (selector == 1 || selector == 2) {
            const auto value = selector == 1 ? 55 : 0;
            const bool wasDirectionDemo =
                readVariable(state, "WIDDDEMO") == 55;
            for (const auto* name : {"WIDSDEMO", "WIDTDEMO", "WIDMDEMO",
                                     "CHILDDEMO", "USERDEMO", "WIDDDEMO", "TALKDEMO"}) {
                writeVariable(state, name, value);
            }
            if (selector == 1) {
                for (const auto* name : {"WIDSDEMOWAIT", "WIDTDEMOWAIT", "WIDMDEMOWAIT"}) {
                    writeVariable(state, name, 5);
                }
                // WIDDIRSL.ASM data defaults, initialized by the source
                // module rather than by XDBG. Preserve progress on re-entry.
                if (!runtime_.numericVariables().contains("WIDDDEMO_NOW"))
                    writeVariable(state, "WIDDDEMO_NOW", 1);
                if (!runtime_.numericVariables().contains("WIDDDEMO_NOW2"))
                    writeVariable(state, "WIDDDEMO_NOW2", 1);
                if (!wasDirectionDemo) {
                    writeVariable(state, "PM2_WIDDDEMO_WAIT_REMAINING", 2);
                    writeVariable(state, "PM2_WIDDDEMO_WAIT_ACTIVE", 0);
                }
            } else {
                writeVariable(state, "PM2_WIDDDEMO_WAIT_ACTIVE", 0);
            }
            writeVariable(state, "PM2_XDBG_DEMO_FLAG", value == 55 ? 1 : 0);
            return;
        }
        if (selector == 6 || selector == 7) {
            // The retail build compiles these DEBUG_* bodies down to RET.
            return;
        }
        if (selector == 3) {
            // BBCTOOL3 dumps the physical 8086 SS segment. This native
            // VM has no live 8086 machine stack; expose the real BASIC
            // return-address words instead, explicitly labeled as such.
            // Do not fabricate 1000 original CPU stack words or crash.
            const auto& guest = runtime_.guestMemory();
            const auto cursor = guest.read16(kPc98TextStackCursorWord);
            const auto count = std::min<std::size_t>(cursor / 2U,
                                                     kPc98TextStackStorageWords);
            std::ostringstream dump;
            dump << "PM2X XDBG(3): BASIC TEXTSTACK (not 8086 SS), "
                 << count << " active words:" << std::hex << std::setfill('0');
            for (std::size_t i = count; i > 0; --i)
                dump << ' ' << std::setw(4) << guest.read16(
                    kPc98TextStackAddress + 2U * (i - 1U));
            std::clog << dump.str() << '\n';
            writeVariable(state, "PM2_XDBG_STACK_WORDS", static_cast<int>(count));
            return;
        }
        if (selector == 4) {
            // BBCTOOL3.ASM:XDBG_4N always invokes DISKSV with the literal
            // four-byte filename WWWW. Area 1 is the parent visual buffer;
            // area 2 is the current PM-BASIC TEXT buffer (decoded source).
            const auto area = static_cast<std::uint16_t>(state.bx);
            const auto length = static_cast<std::uint16_t>(state.cx);
            std::vector<std::uint8_t> bytes;
            if (area != 2U) { // ASM defaults even unknown BX to area 1.
                const auto addr = guestBuffers_.visualTextAddress();
                for (std::uint32_t i=0;i<length;++i) {
                    auto byte = guestBuffers_.visualTextByteAt(
                        addr.segment,static_cast<std::uint16_t>(addr.offset+i));
                    if (!byte) throw Error("XDBG(4) visual buffer is not mapped");
                    bytes.push_back(*byte);
                }
            } else {
                // BBTEXT.ASM appends multi-file LOAD texts into one TEXTBUF;
                // loadProgram() tracks that exact known byte range. As with
                // other guest reads, don't invent bytes beyond the mapped
                // source and BBUNLOCK terminator.
                if (length > latestScriptTextBufferBytes_.size())
                    throw Error("XDBG(4,2) exceeds the mapped TEXTBUF source range");
                bytes.assign(latestScriptTextBufferBytes_.begin(),
                             latestScriptTextBufferBytes_.begin()+length);
            }
            // Original DISKSV writes to its current game drive. The
            // configurable save directory is the host drive mapping.
            if (classicSaveDirectory_.empty())
                throw Error("XDBG(4) has no mapped game/save drive");
            const auto path = classicSaveDirectory_ / "WWWW";
            std::ofstream dump(path,std::ios::binary|std::ios::trunc);
            if (!dump) throw Error("XDBG(4) cannot open WWWW dump file");
            dump.write(reinterpret_cast<const char*>(bytes.data()),
                       static_cast<std::streamsize>(bytes.size()));
            if (!dump) throw Error("XDBG(4) failed writing WWWW dump file");
            lastAsmBufferDump_ = std::move(bytes);
            return;
        }
        if (selector != 5) return; // Source dispatch's unknown selector is RET.
        // XDBG_5N returns AX=1 only when WIDSDEMO is 55.
        const auto demoFlag = readVariable(state, "WIDSDEMO") == 55 ? 1 : 0;
        writeVariable(state, "PM2_XDBG_DEMO_FLAG", demoFlag);
        state.ax = demoFlag;
    });

    nativeApi_.registerFunction("P98F", [this](PmBasicAbiState& state) {
        // KOSO/BBCTOOL3.ASM:P98F_01 copies all four planes of the complete
        // 80-byte x 400-scanline VRAM0 page to VRAM1, then selects write bank
        // zero. Pc98VideoState owns both physical pages and both selectors.
        // P98F dispatches on REG_AX but never writes REG_AX; state.ax is that
        // source register, so preserve the selected operation on every path.
        constexpr std::size_t kScreenPixels = 640U * 400U;
        const auto selector = static_cast<std::uint8_t>(state.ax);
        if (selector < 1U || selector > 3U) return;
        writeVariable(state, "PM2_P98F_LAST_OP", selector);
        switch (selector) {
        case 1: {
            // Copy always FROM bank0, even if bank1 was previously selected.
            Pc98VideoCommands::copyPage(video_, HardwarePage::Page0,
                                        HardwarePage::Page1);
            // A full P98F(1) copy overwrites page 1 completely. Transfer
            // source-pixel provenance with the pixels: do not merely OR page 1.
            for (const auto& [name, mask] : runtime_.numericVariables()) {
                if (!name.starts_with("PM2_RASTER_PAGE_MASK_")) continue;
                const auto copied = (mask & 1) != 0 ? (mask | 2) : (mask & ~2);
                runtime_.setVariable(name, copied);
            }
            Pc98VideoCommands::selectPages(video_, video_.displayPage(),
                                           HardwarePage::Page0);
            writeVariable(state, "PM2_P98F_RPG_ACTIVE", 1);
            writeVariable(state, "PM2_P98F_WRITE_BANK", 0);
            writeVariable(state, "PM2_P98F_PAGE_COPY_PIXELS", kScreenPixels);
            break;
        }
        case 2: {
            // VRM98DP and VRM98WT independently select display and write
            // banks; never conflate the display page with the write surface.
            const int displayBank = static_cast<std::uint16_t>(state.bx) & 1U;
            const int writeBank = static_cast<std::uint16_t>(state.cx) & 1U;
            writeVariable(state, "PM2_P98F_REDRAW_LAYER", state.bx);
            writeVariable(state, "PM2_P98F_REDRAW_PAGE", state.cx);
            Pc98VideoCommands::selectPages(
                video_, static_cast<HardwarePage>(displayBank),
                static_cast<HardwarePage>(writeBank));
            writeVariable(state, "PM2_P98F_DISPLAY_BANK", displayBank);
            writeVariable(state, "PM2_P98F_WRITE_BANK", writeBank);
            break;
        }
        case 3:
            // P98F_03 copies the full REG_BX word into SW_ANALOG. V98SETCLR
            // selects modes 0..3 and falls back to normal analog otherwise.
            writeVariable(state, "PM2_P98F_DISPLAY_MODE", state.bx);
            break;
        default:
            // BBCTOOL3 compares AL and returns unchanged for unknown selectors.
            break;
        }
    });

    nativeApi_.registerFunction("PARC", [this, syncParentEditorTextMirrors,
                                          transformParentEditorText](PmBasicAbiState& state) {
        const auto callIdentity =
            childRuntime_.beginCall(state.retryingPendingCall);
        struct PendingCallCompletion {
            Pc98ChildRuntime& runtime;
            PmBasicAbiState& state;
            ~PendingCallCompletion() {
                const bool remainsPending =
                    state.yield && state.repeatOnYield;
                runtime.finishCall(remainsPending);
            }
        } pendingCallCompletion{childRuntime_, state};
        // BBCTOOL3.ASM:2368-2389 compares AL, not AX. The child CPU
        // registers are not REG_TABLE: PARC_LOAD publishes AX/BX and
        // PARC_CHILD_RUN publishes BX only.
        const auto selector = static_cast<std::uint8_t>(state.ax);
        // ENDING MAINLP02N stores EDTEXTSEG:EDTEXTOFS and a separate work
        // address. PRNTEXT/EDTEXT use these child-owned WORDs, not an implicit
        // pointer to the parent's latest buffer. Our native adapter only
        // maps the canonical parent visual allocation; reject other bindings
        // rather than silently reading a different address.
        const auto requireEndingEditorBinding = [&]() {
            const auto address = guestBuffers_.visualTextAddress();
            const auto offset = static_cast<std::uint16_t>(
                readVariable(state, "PM2_ENDING_EDITOR_OFFSET"));
            const auto segment = static_cast<std::uint16_t>(
                readVariable(state, "PM2_ENDING_EDITOR_SEGMENT"));
            const auto workOffset = static_cast<std::uint16_t>(
                readVariable(state, "PM2_ENDING_WORK_OFFSET"));
            const auto workSegment = static_cast<std::uint16_t>(
                readVariable(state, "PM2_ENDING_WORK_SEGMENT"));
            if (offset != address.offset || segment != address.segment ||
                workOffset != static_cast<std::uint16_t>(offset + 8192U) ||
                workSegment != segment || !parentVisualTextAt(segment, offset)) {
                throw Error("ENDING.COM editor buffer not bound to mapped parent DATA");
            }
        };
        const auto readEndingEditorText = [&]() {
            requireEndingEditorBinding();
            return syncParentEditorTextMirrors(state);
        };
        struct ChildRegisterBoundary {
            PmBasicAbiState& state;
            std::uint8_t selector;
            std::array<std::int32_t, 8> input;
            ~ChildRegisterBoundary() {
                if (selector != 1 && selector != 2) return;
                for (std::size_t i = selector == 1 ? 2U : 0U; i < input.size(); ++i) {
                    if (i == 1U) continue; // EXIT_STATUS is the BX result
                    state.setRegister(i, input[i]);
                }
            }
        } childRegisters{state, selector, state.registers()};
        // The six parent DATA words are retained independently of the loaded
        // child. PARC(2) changes only 01..05; CHILD_PROCESS_JUMP copies all
        // six to offsets 132h..13Ch. Keep named WORD mirrors (the native
        // adapter does not execute a real child PSP or expose these offsets).
        constexpr std::array<const char*, 6> childParamNames{
            "CH_PARAM01", "CH_PARAM02", "CH_PARAM03", "CH_PARAM04",
            "CH_PARAM05", "CH_PARAM06"};
        std::array<std::uint16_t, 6> previousParameters{};
        for (std::size_t i = 0; i < previousParameters.size(); ++i)
            previousParameters[i] = static_cast<std::uint16_t>(
                readVariable(state, childParamNames[i]));
        const auto publishChildFrame = [&](const Pc98ChildCallFrame& frame) {
            writeVariable(state, "PM2_CHILD_FRAME_FUNCTION", frame.function);
            writeVariable(state, "PM2_CHILD_FRAME_SUBFUNCTION", frame.subfunction);
            for (std::size_t i = 0; i < frame.parameters.size(); ++i)
                writeVariable(state, indexedName("PM2_CHILD_FRAME_PARAMETER", i + 1),
                              frame.parameters[i]);
        };
        const auto loadFrame = [&]() {
            // PARC_LOAD does not copy DX/SI/DI/BP/ES into CH_PARAM.
            auto frame = decodePc98ChildRun(state, previousParameters, 0);
            frame.parameters = previousParameters;
            publishChildFrame(frame);
        };
        switch (selector) {
        case 1: {
            std::string childName;
            if (state.callOrigin == PmBasicAbiCallOrigin::Source) {
                if (!state.readGuestString) {
                    throw Error("PARC(1) source call has no guest string reader");
                }
                // The source CALL binder writes each literal to USERSTRING
                // before entering the native function. SI therefore points
                // at the final literal, which is the child COM name in the
                // original PARC(1) call contract.
                childName = state.readGuestString(
                    static_cast<std::uint16_t>(state.si));
            } else if (!state.stringArguments.empty()) {
                childName = state.stringArguments.front();
            }
            if (!childName.empty()) {
                const auto child = normalized(childName);
                const auto missingChildCommand = [&]() {
                    throw Error("MISSING PARC(1) child command " + child +
                                " BX=" + std::to_string(
                                    static_cast<std::uint16_t>(state.bx)) +
                                " CX=" + std::to_string(
                                    static_cast<std::uint16_t>(state.cx)) +
                                " from " + state.sourceScript);
                };
                if (child == "ENDING.COM") {
                    // KOSO10/11 MAINLP01N compares AL and ignores BX.
                    const auto loadCommand = static_cast<std::uint8_t>(state.bx);
                    // MAINLP has a plain RET for unregistered AL values.
                    // A registered non-init load+run still needs its actual
                    // leaf dispatch; keep the explicit unsupported error.
                    if (loadCommand >= 2U && loadCommand <= 19U) {
                        missingChildCommand();
                    }
                    // The active process image, not this TXT caller's name or
                    // an ever-loaded mirror flag, owns later PARC(2) dispatch.
                    activateChildImage(state, Pc98ChildModule::Ending);
                    loadFrame();
                    writeVariable(state, "PM2_CHILD_ENDING_LOAD_COUNT",
                        readVariable(state, "PM2_CHILD_ENDING_LOAD_COUNT") + 1);
                    state.ax = 0;
                    state.bx = 0;
                } else if (child == "DSKTOOL.COM") {
                    // KOSO10/11 MAINLP01N compares AL and ignores BX.
                    const auto loadCommand = static_cast<std::uint8_t>(state.bx);
                    // MAINLP has a plain RET for unregistered AL values.
                    // A registered non-init load+run still needs its actual
                    // leaf dispatch; keep the explicit unsupported error.
                    if ((loadCommand >= 2U && loadCommand <= 9U) ||
                        loadCommand == 101U || loadCommand == 102U ||
                        (loadCommand >= 201U && loadCommand <= 203U)) {
                        missingChildCommand();
                    }
                    initializeDiskPresentation();
                    // CHILD_PROCESS_LOAD copies CHILDDEMO into the newly
                    // loaded COM PSP at +13Eh. DSKTOOL reads that DEBUGXX
                    // snapshot; later XDBG(2) changes the parent word only.
                    activateChildImage(state, Pc98ChildModule::DiskTool);
                    loadFrame();
                    state.ax = 0;
                    state.bx = 0;
                } else if (child == "NAMEIN.COM") {
                    // NAMEIN FUNCTION_ENTRY calls MAINLP unconditionally.
                    // A yielded name-entry UI is the same child invocation,
                    // not another CHILD_PROCESS_LOAD with a fresh DEBUGXX.
                    if (!state.retryingPendingCall ||
                        childRuntime_.identity().module != Pc98ChildModule::NameIn) {
                        activateChildImage(state, Pc98ChildModule::NameIn);
                        loadFrame();
                    }
                    // Pin the pending call to the newly loaded image, rather
                    // than the image that was present before PARC_LOAD.
                    (void)childRuntime_.beginCall(false);
                    processNameInChild(state);
                    // CHILD_PROCESS_LOAD leaves AX=0 on success and
                    // NAMEIN publishes its exit status only on return.
                    state.ax = 0;
                    if (!state.yield) applyPc98ChildRunResult(0, state);
                } else if (!provider_.resources().has(child)) {
                    // CHILD_PROCESS_LOAD returns AX=1 after DISKLD fails and
                    // PARC_LOAD skips CHILD_PROCESS_JUMP. Preserve BX/CX and
                    // return to the script so it can inspect the load status.
                    state.ax = 1;
                } else {
                    missingChildCommand();
                }
            } else {
                throw Error("PARC(1) missing child COM name");
            }
            break;
        }
        case 2: {
            // CHILD_PROCESS_JUMP reads the child image's EXIT_STATUS at +108h.
            // Both recovered MAINLP dispatchers compare AL, not the full AX.
            const auto frame = decodePc98ChildRun(state, previousParameters, 0);
            if (!state.retryingPendingCall) {
                for (std::size_t i = 0; i < 5U; ++i)
                    writeVariable(state, childParamNames[i],
                                  pc98SignedWordProjection(frame.parameters[i]));
                publishChildFrame(frame);
            }
            const auto childCommand = static_cast<std::uint8_t>(frame.function);
            const auto diskExitStatus = [&]() {
                return static_cast<std::uint16_t>(readVariable(state, "PM2_DISK_CHILD_EXIT_STATUS"));
            };
            // Child MDATACOPY reads fixed-size fields from parent DATA, not
            // from source argument text or an auxiliary string cache.
            const auto readChildField = [&](std::int32_t address, std::size_t length) {
                if (!state.readGuestByte) throw Error("PARC(2) missing parent DATA reader");
                std::string field;
                field.reserve(length);
                for (std::size_t i = 0; i < length; ++i) {
                    const char ch = static_cast<char>(state.readGuestByte(
                        static_cast<std::uint16_t>(address + i)));
                    field.push_back(ch);
                }
                return field;
            };
            // WIDDATSL MDATACOPY uses REP MOVSB, including bytes after EOS.
            // Keep the resident byte record and derive the VTX string separately.
            const auto visibleChildField = [](const std::string& field) {
                return field.substr(0, field.find('\0'));
            };
            do {
            if (callIdentity.module == Pc98ChildModule::NameIn) {
                // NAMEIN.ASM FUNCTION_ENTRY calls MAINLP without inspecting
                // FUNCTION_NUM. PARC(2) jumps to the same resident image.
                processNameInChild(state);
                if (!state.yield) applyPc98ChildRunResult(0, state);
                break;
            }
            if (callIdentity.module == Pc98ChildModule::Ending &&
                childCommand == 2) {
                // The original EECALC handshake passes PARC(3,1)'s actual
                // buffer address to ENDING.COM function 2. This child-owned
                // selector also works after a parent LOAD changes provenance.
                const auto offset = static_cast<std::uint16_t>(state.cx);
                const auto segment = static_cast<std::uint16_t>(state.dx);
                const auto text = parentVisualTextAt(segment, offset);
                if (!text || offset != guestBuffers_.visualTextAddress().offset ||
                    segment != guestBuffers_.visualTextAddress().segment) {
                    throw Error("ENDING.COM bootstrap received unmapped ES:DI visual buffer");
                }
                writeVariable(state, "PM2_ENDING_EDITOR_OFFSET", offset);
                writeVariable(state, "PM2_ENDING_EDITOR_SEGMENT", segment);
                writeVariable(state, "PM2_ENDING_WORK_OFFSET",
                              static_cast<std::uint16_t>(offset + 8192U));
                writeVariable(state, "PM2_ENDING_WORK_SEGMENT", segment);
                // Retain the old OPENING presentation fields as mirrors. They
                // are not consulted when selecting the loaded module.
                writeVariable(state, "PM2_OPENING_EDITOR_OFFSET", offset);
                writeVariable(state, "PM2_OPENING_EDITOR_SEGMENT", segment);
                writeVariable(state, "PM2_OPENING_EDITOR_WORK_OFFSET",
                              static_cast<std::uint16_t>(offset + 8192U));
                writeVariable(state, "PM2_OPENING_EDITOR_WORK_SEGMENT", segment);
                writeStringVariable(state, "PM2_CHILD_ENDING_VISUAL_TEXT", *text);
                writeVariable(state, "PM2_CHILD_ENDING_VISUAL_BYTES",
                              static_cast<std::int32_t>(text->size()));
                writeVariable(state, "PM2_CHILD_ENDING_BUFFER_OFFSET", offset);
                writeVariable(state, "PM2_CHILD_ENDING_BUFFER_SEGMENT", segment);
                writeVariable(state, "PM2_CHILD_ENDING_FUNCTION", state.bx);
                writeVariable(state, "PM2_CHILD_ENDING_SUBFUNCTION", state.cx);
                writeVariable(state, "PM2_CHILD_ENDING_PARAM01", segment);
                writeVariable(state, "PM2_CHILD_ENDING_CALL_COUNT",
                    readVariable(state, "PM2_CHILD_ENDING_CALL_COUNT") + 1);
                state.bx = 0;
                break;
            }
            // ENDING.COM remains loaded across LOAD boundaries. The retail
            // EE scripts continue invoking that same child; selectors not
            // explicitly adapted below must never fall through to DSKTOOL's
            // overlapping numbers or fake successful rendering.
            const auto command = childCommand;
            // Original KOSO10/MAINLP.ASM dispatches selectors 3/4 through
            // PRNTEXT before the later ENDING page/scroll consumers.
            if (callIdentity.module == Pc98ChildModule::Ending &&
                (command < 14 || command > 17)) {
                switch (command) {
                case 3: { // CHK_PRINT: VTXPFC, size 0, color 15, line 16.
                    const auto text = readEndingEditorText();
                    auto& target = video_.legacyWritePage();
                    constexpr std::size_t kVisiblePixels = 640U * 400U;
                    if (target.indexedPixels.size() != kVisiblePixels ||
                        target.alpha.size() != kVisiblePixels) {
                        throw Error("ENDING.COM visible VTX surface is invalid");
                    }
                    const auto output = dispatchPc98VtxText(
                        text, readVariable(state, "PM2_ENDING_TEXT_X"),
                        readVariable(state, "PM2_ENDING_TEXT_Y"),
                        16, 0, 15U, Pc98VtxWriteMode::Fuchi,
                        target.indexedPixels, target.alpha,
                        pc98GlyphAtlas_.get());
                    target.active = true;
                    target.sourceScript = state.sourceScript;
                    target.sourceLine = state.sourceLine;
                    writeVariable(state, "PM2_ENDING_CHK_PRINT_INK_PIXELS",
                                  output.inkPixels);
                    writeVariable(state, "PM2_CODE01_VTXPFC_CALLS",
                        readVariable(state, "PM2_CODE01_VTXPFC_CALLS") +
                        static_cast<std::int32_t>(output.callbackCount));
                    writeVariable(state, "PM2_ENDING_CHK_PRINT_EMIT_COUNT",
                        readVariable(state, "PM2_ENDING_CHK_PRINT_EMIT_COUNT") + 1);
                    writeStringVariable(state, "PM2_ENDING_CHK_PRINT_TEXT", text);
                    recordTextEvent(ScriptTextEventKind::VisualText, state, 0, text);
                    state.bx = 0;
                    break;
                }
                case 4: { // ENDTEXT1N: VTXPOR, size 0, color 0.
                    const auto text = readEndingEditorText();
                    auto& target = video_.legacyWritePage();
                    constexpr std::size_t kVisiblePixels = 640U * 400U;
                    if (target.indexedPixels.size() != kVisiblePixels ||
                        target.alpha.size() != kVisiblePixels) {
                        throw Error("ENDING.COM visible VTX surface is invalid");
                    }
                    const int lineHeight = readVariable(
                        state, "PM2_ENDING_LINE_HEIGHT") > 0
                        ? readVariable(state, "PM2_ENDING_LINE_HEIGHT") : 22;
                    const auto output = dispatchPc98VtxText(
                        text, readVariable(state, "PM2_ENDING_TEXT_X"),
                        readVariable(state, "PM2_ENDING_TEXT_Y"),
                        lineHeight, 0, 0U, Pc98VtxWriteMode::Or,
                        target.indexedPixels, target.alpha,
                        pc98GlyphAtlas_.get());
                    writeStringVariable(state, "PM2_ENDING_RENDERED_TEXT", text);
                    target.active = true;
                    target.sourceScript = state.sourceScript;
                    target.sourceLine = state.sourceLine;
                    writeVariable(state, "PM2_ENDING_VISIBLE_VTX_GLYPHS",
                                  output.callbackCount);
                    writeVariable(state, "PM2_CODE01_VTXPOR_CALLS",
                        readVariable(state, "PM2_CODE01_VTXPOR_CALLS") +
                        static_cast<std::int32_t>(output.callbackCount));
                    writeVariable(state, "PM2_ENDING_TEXT_EMIT_COUNT",
                                  readVariable(state, "PM2_ENDING_TEXT_EMIT_COUNT") + 1);
                    recordTextEvent(ScriptTextEventKind::VisualText, state, 0, text);
                    state.bx = 0;
                    break;
                }
                case 5: // PRNTX_LC_SET: PC-98 text cursor column and scanline.
                    if (state.cx < 0 || state.cx >= 80 ||
                        state.dx < 0 || state.dx >= 400) {
                        throw Error("ENDING.COM text cursor outside PC-98 screen");
                    }
                    writeVariable(state, "PM2_ENDING_TEXT_X", state.cx);
                    writeVariable(state, "PM2_ENDING_TEXT_Y", state.dx);
                    state.bx = 0;
                    break;
                case 6: // EDT_CENTER: mutate the parent editor stream now.
                    requireEndingEditorBinding();
                    static_cast<void>(transformParentEditorText(
                        state, Pc98EndingEditorMode::Center));
                    state.bx = 0;
                    break;
                case 8: // EDT_RIGHTCUT: wrap the parent editor stream now.
                    requireEndingEditorBinding();
                    static_cast<void>(transformParentEditorText(
                        state, Pc98EndingEditorMode::RightCut));
                    state.bx = 0;
                    break;
                case 9: { // MAINLP09N: timed scroll parameters, not a draw call.
                    if (state.cx < 0 || state.cx > 3600 ||
                        state.dx < 1 || state.dx > 1630 ||
                        state.si < 1 || state.si > 400) {
                        throw Error("ENDING.COM scroll timing/count/step outside bounds");
                    }
                    writeVariable(state, "PM2_ENDING_SCROLL_WAIT", state.cx);
                    writeVariable(state, "PM2_ENDING_SCROLL_COUNT", state.dx);
                    writeVariable(state, "PM2_ENDING_SCROLL_STEP", state.si);
                    state.bx = 0;
                    break;
                }
                case 10: { // MAINLP10N: viewport uses VRAM *byte* x coordinates.
                    // PARC(2,10,x,y,w,h) maps x/y/w/h to CX/DX/SI/DI.
                    // Width is measured in PC-98 VRAM bytes, not pixels.
                    if (state.cx < 0 || state.cx >= 80 ||
                        state.dx < 0 || state.dx >= 400 ||
                        state.si < 1 || state.si > 80 ||
                        state.di < 1 || state.di > 400 ||
                        state.cx + state.si > 80 || state.dx + state.di > 400) {
                        throw Error("ENDING.COM scroll viewport outside 640x400 screen");
                    }
                    writeVariable(state, "PM2_ENDING_SCROLL_X_BYTES", state.cx);
                    writeVariable(state, "PM2_ENDING_SCROLL_Y", state.dx);
                    writeVariable(state, "PM2_ENDING_SCROLL_WIDTH_BYTES", state.si);
                    writeVariable(state, "PM2_ENDING_SCROLL_HEIGHT", state.di);
                    state.bx = 0;
                    break;
                }
                case 11: { // MAINLP11N: text line advance in scanlines.
                    if (state.cx < 1 || state.cx > 64) {
                        throw Error("ENDING.COM text line advance outside 1..64");
                    }
                    writeVariable(state, "PM2_ENDING_LINE_HEIGHT", state.cx);
                    state.bx = 0;
                    break;
                }
                case 19: { // MAINLP19N: number of lines printed by VRMPRINT.
                    if (state.cx < 1 || state.cx > 256) {
                        throw Error("ENDING.COM printed line count outside 1..256");
                    }
                    writeVariable(state, "PM2_ENDING_PRINT_LINE_COUNT", state.cx);
                    state.bx = 0;
                    break;
                }
                case 13: { // ENDTEXT3GET: draw into the actual source page.
                    // ENDTEXT3GET compares BX with 2 and 3; all other
                    // WORD values fall through to ARA006 (page 1).
                    const int page = endingStaffPage(state.cx);
                    const int lineHeight = readVariable(state, "PM2_ENDING_LINE_HEIGHT") > 0
                        ? readVariable(state, "PM2_ENDING_LINE_HEIGHT") : 22;
                    rasterizeEndingTextMonochrome(
                        endingPageView(video_, page + 5),
                        readEndingEditorText(), kEndingStaffWidth,
                        kEndingStaffHeights[static_cast<std::size_t>(page - 1)],
                        lineHeight, pc98GlyphAtlas_.get(),
                        readVariable(state, "PM2_ENDING_TEXT_X"),
                        readVariable(state, "PM2_ENDING_TEXT_Y"),
                        readVariable(state,
                            "PM2_ENDING_EDITOR_BYTES_TRANSFORMED") != 0);
                    writeVariable(state, endingPageValidKey(page + 5), 1);
                    writeStringVariable(state,
                        "PM2_ENDING_STAFF_PAGE_" + std::to_string(page), {});
                    writeVariable(state, "PM2_ENDING_STAFF_RASTER_COUNT",
                                  readVariable(state, "PM2_ENDING_STAFF_RASTER_COUNT") + 1);
                    state.bx = 0;
                    break;
                }
                case 7:  // ENDTEXT2N: ARA005 (60 bytes x 1000 rows) to visible VRAM.
                case 12: { // ENDTEXT3N: ARA006..008 staff pages to visible VRAM.
                    const bool textPage = command == 7;
                    const int staffPage = endingStaffPage(state.cx);
                    const int page = textPage ? 5 : staffPage + 5;
                    const int sourceWidth = textPage ? kEndingTextRasterWidth
                                                     : kEndingStaffWidth;
                    const int pageHeight = textPage ? kEndingTextRasterHeight
                        : kEndingStaffHeights[static_cast<std::size_t>(
                            staffPage - 1)];
                    auto sourceView = endingPageView(video_, page);
                    const auto setting = [&](std::string_view name, int fallback) {
                        const auto key = std::string(name);
                        return runtime_.numericVariables().contains(key)
                            ? readVariable(state, key) : fallback;
                    };
                    const int xBytes = setting("PM2_ENDING_SCROLL_X_BYTES", 10);
                    const int y = setting("PM2_ENDING_SCROLL_Y", 140);
                    const int widthBytes = setting("PM2_ENDING_SCROLL_WIDTH_BYTES", 60);
                    const int height = setting("PM2_ENDING_SCROLL_HEIGHT", 200);
                    const int count = setting("PM2_ENDING_SCROLL_COUNT", 100);
                    const int step = setting("PM2_ENDING_SCROLL_STEP", 2);
                    const int wait = setting("PM2_ENDING_SCROLL_WAIT", 4);
                    if (xBytes < 0 || widthBytes < 1 || widthBytes > 80 ||
                        xBytes > 80 - widthBytes || y < 0 || height < 1 ||
                        height > 400 || y > 400 - height ||
                        count < 1 || step < 1 ||
                        static_cast<std::int64_t>(count - 1) * step + height > pageHeight ||
                        video_.legacyWritePage().indexedPixels.size() != 640U * 400U ||
                        video_.legacyWritePage().alpha.size() != 640U * 400U) {
                        throw Error("ENDING.COM scroll bounds/source exceeded");
                    }
                    const auto scrollOrigin = toGraphPixelPoint({xBytes, y});
                    const auto scrollWidth = toGraphPixelPoint({widthBytes, 0});
                    if (!scrollOrigin || !scrollWidth) {
                        throw Error("ENDING.COM scroll graph-byte range overflow");
                    }
                    const int existing = setting("PM2_ENDING_ANIM_SELECTOR", 0);
                    if (existing != 0 && existing != command) {
                        throw Error("ENDING.COM different animation still in progress");
                    }
                    if (existing == 0 && textPage) {
                        const int lineHeight = setting("PM2_ENDING_LINE_HEIGHT", 22);
                        rasterizeEndingTextMonochrome(
                            sourceView,
                            readEndingEditorText(), sourceWidth,
                            pageHeight, lineHeight, pc98GlyphAtlas_.get(),
                            setting("PM2_ENDING_TEXT_X", 0),
                            setting("PM2_ENDING_TEXT_Y", 0),
                            setting("PM2_ENDING_EDITOR_BYTES_TRANSFORMED", 0) != 0);
                        writeVariable(state, endingPageValidKey(page), 1);
                        writeStringVariable(state,
                            "PM2_ENDING_TEXT_RASTER_ARA005", {});
                        writeVariable(state, "PM2_ENDING_TEXT_RASTER_COUNT",
                                      setting("PM2_ENDING_TEXT_RASTER_COUNT", 0) + 1);
                    }
                    if (readVariable(state, endingPageValidKey(page)) == 0) {
                        throw Error(textPage ? "ENDING.COM ARA005 text page missing"
                                             : "ENDING.COM staff scroll without a populated source page");
                    }
                    writeStringVariable(state,
                        textPage ? "PM2_ENDING_TEXT_RASTER_ARA005"
                                 : "PM2_ENDING_STAFF_PAGE_" +
                                       std::to_string(staffPage), {});
                    if (existing == 0) {
                        writeVariable(state, "PM2_ENDING_ANIM_SELECTOR", command);
                        writeVariable(state, "PM2_ENDING_ANIM_FRAME", 0);
                        writeVariable(state, "PM2_ENDING_SCROLL_CHANGED_PIXELS", 0);
                    } else {
                        // VRMSCROLL/VRMPRINT wait on VSYNCC; a host resume
                        // request is not proof that TMVEWT has expired.
                        if (hostWaitResumeNative_ == "PARC") hostWaitResumeNative_.clear();
                        if (interactive_ && readVariable(state, "PM2_VSYNC_MAIN_REMAINING") > 0) {
                            state.yield = true;
                            state.repeatOnYield = true;
                            state.yieldReason = "ENDING.COM frame pacing";
                            break;
                        }
                    }
                    const int copyWidth = std::min(scrollWidth->xPixels, sourceWidth);
                    // ARA006..8 have only 40 source bytes per row; copying a
                    // 60-byte viewport must not read beyond the one-plane page.
                    // The 60-byte ARA005 page can fill the whole viewport.
                    int frame = setting("PM2_ENDING_ANIM_FRAME", 0);
                    while (frame < count) {
                        std::int32_t changed = setting("PM2_ENDING_SCROLL_CHANGED_PIXELS", 0);
                        for (int row = 0; row < height; ++row) {
                            const auto targetRow = static_cast<std::size_t>(
                                                       scrollOrigin->yScanline + row) * 640U +
                                                   static_cast<std::size_t>(
                                                       scrollOrigin->xPixels);
                            for (int column = 0; column < copyWidth; ++column) {
                                const auto index = targetRow + static_cast<std::size_t>(column);
                                const auto color = endingRedPlanePixel(
                                    video_.legacyWritePage().indexedPixels[index],
                                    endingMonochromePixel(sourceView, column,
                                                          frame * step + row));
                                if (video_.legacyWritePage().indexedPixels[index] != color &&
                                    changed < std::numeric_limits<std::int32_t>::max()) ++changed;
                                video_.legacyWritePage().indexedPixels[index] = color;
                                video_.legacyWritePage().alpha[index] = 255U;
                            }
                        }
                        video_.legacyWritePage().active = true;
                        video_.legacyWritePage().sourceScript = state.sourceScript;
                        video_.legacyWritePage().sourceLine = state.sourceLine;
                        writeVariable(state, "PM2_ENDING_SCROLL_CHANGED_PIXELS", changed);
                        writeVariable(state, "PM2_ENDING_SCROLL_FRAMES_COPIED",
                                      setting("PM2_ENDING_SCROLL_FRAMES_COPIED", 0) + 1);
                        writeVariable(state, "PM2_ENDING_ANIM_FRAME", ++frame);
                        if (interactive_) {
                            // One completed indexed-color frame is visible to
                            // RetailSession before the next PARC retry. Wait is
                            // measured in the host's 60 Hz logical ticks. The
                            // source also waits after the last MOV1VR before
                            // returning from VRMSCROLL.
                            writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", wait);
                            writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", wait > 0 ? 1 : 0);
                            state.yield = true;
                            state.repeatOnYield = true;
                            state.yieldReason = "ENDING.COM frame pacing";
                            break;
                        }
                    }
                    if (frame == count && !state.yield) {
                        writeVariable(state, "PM2_ENDING_ANIM_SELECTOR", 0);
                        writeVariable(state, "PM2_ENDING_ANIM_FRAME", 0);
                        writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", 0);
                        writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 0);
                    }
                    state.bx = 0;
                    break;
                }
                case 18: { // ENDTEXT2PRN: VRMPRINT glyph columns with per-cell waits.
                    const auto setting = [&](std::string_view name, int fallback) {
                        const auto key = std::string(name);
                        return runtime_.numericVariables().contains(key)
                            ? readVariable(state, key) : fallback;
                    };
                    const int lines = setting("PM2_ENDING_PRINT_LINE_COUNT", 10);
                    constexpr int kColumns = 26; // PRNT_V_SIZ_X 52 / 2 bytes.
                    constexpr int kTileWidth = 16; // two byte columns.
                    constexpr int kTileHeight = 23; // MAINLP PRNT_HIGHT.
                    constexpr int kScreenX = 10 * 8;
                    constexpr int kScreenY = 84;
                    constexpr int kViewHeight = 276;
                    if (lines < 1 || lines > 40 ||
                        video_.legacyWritePage().indexedPixels.size() != 640U * 400U ||
                        video_.legacyWritePage().alpha.size() != 640U * 400U) {
                        throw Error("ENDING.COM VRMPRINT line count/surface invalid");
                    }
                    const int existing = setting("PM2_ENDING_ANIM_SELECTOR", 0);
                    if (existing != 0 && existing != command)
                        throw Error("ENDING.COM different animation still in progress");
                    auto sourceView = endingPageView(video_, 5);
                    if (existing == 0) {
                        rasterizeEndingTextMonochrome(
                            sourceView, readEndingEditorText(),
                            kEndingTextRasterWidth, kEndingTextRasterHeight,
                            setting("PM2_ENDING_LINE_HEIGHT", 22), pc98GlyphAtlas_.get(),
                            setting("PM2_ENDING_TEXT_X", 0),
                            setting("PM2_ENDING_TEXT_Y", 0),
                            setting("PM2_ENDING_EDITOR_BYTES_TRANSFORMED", 0) != 0);
                        writeVariable(state, endingPageValidKey(5), 1);
                        writeStringVariable(state,
                            "PM2_ENDING_TEXT_RASTER_ARA005", {});
                        writeVariable(state, "PM2_ENDING_ANIM_SELECTOR", command);
                        writeVariable(state, "PM2_ENDING_ANIM_FRAME", 0);
                        writeVariable(state, "PM2_ENDING_PRINT_CELLS", 0);
                        writeVariable(state, "PM2_ENDING_PRINT_SCROLL_PHASE", 0);
                        writeVariable(state, "PM2_ENDING_PRINT_SCROLL_STEPS", 0);
                    } else {
                        // VRMSCROLL/VRMPRINT wait on VSYNCC; a host resume
                        // request is not proof that TMVEWT has expired.
                        if (hostWaitResumeNative_ == "PARC") hostWaitResumeNative_.clear();
                        if (interactive_ && readVariable(state, "PM2_VSYNC_MAIN_REMAINING") > 0) {
                            state.yield = true;
                            state.repeatOnYield = true;
                            state.yieldReason = "ENDING.COM frame pacing";
                            break;
                        }
                    }
                    if (readVariable(state, endingPageValidKey(5)) == 0)
                        throw Error("ENDING.COM VRMPRINT source page missing");
                    int frame = setting("PM2_ENDING_ANIM_FRAME", 0);
                    const int total = lines * kColumns;
                    while (frame < total) {
                        const int line = frame / kColumns;
                        const int column = frame % kColumns;
                        if (column == 0) {
                            // VRMPRINT (MAINLP.ASM): each source line presets
                            // TMVSET(30) before VRMPRINT_LIN, whose per-glyph
                            // TMVSET replaces the initial timer before the
                            // first wait. Do not invent an extra 30-tick hold.
                            writeVariable(state, "PM2_ENDING_LAST_LINE_TIMER_PRESET", 30);
                        }
                        if (line >= 12 && column == 0) {
                            // MAINLP VRMPRINT_SCRL_LOOP makes four 5-scanline
                            // moves and then a final 3-scanline move; each is
                            // individually presented after TMVSET(3)/TMVEWT.
                            // Keep the phase separate from the glyph cursor so
                            // checkpoint restore does not replay any move.
                            int phase = setting("PM2_ENDING_PRINT_SCROLL_PHASE", 0);
                            if (phase < 0 || phase > 5)
                                throw Error("ENDING.COM invalid saved VRMPRINT scroll phase");
                            while (phase < 5) {
                                const int displacement = phase < 4 ? 5 : 3;
                                // Original MOV1VR reads ARA005, not the
                                // previous visible frame. VY1 and VY2 advance
                                // cumulatively within this five-stage scroll.
                                const int delta = phase < 4 ? (phase + 1) * 5 : 23;
                                const int sourceY = (line - 12) * kTileHeight + delta;
                                for (int row = 0; row < kViewHeight - delta; ++row) {
                                    for (int x = 0; x < 52 * 8; ++x) {
                                        const auto dst = static_cast<std::size_t>(kScreenY + row) * 640U + kScreenX + x;
                                        video_.legacyWritePage().indexedPixels[dst] =
                                            endingRedPlanePixel(
                                                video_.legacyWritePage().indexedPixels[dst],
                                                endingMonochromePixel(sourceView, x, sourceY + row));
                                        video_.legacyWritePage().alpha[dst] = 255U;
                                    }
                                }
                                // MOV1VR leaves the rows below VY2 untouched;
                                // the following glyph transfers overwrite them.
                                video_.legacyWritePage().active = true;
                                video_.legacyWritePage().sourceScript = state.sourceScript;
                                video_.legacyWritePage().sourceLine = state.sourceLine;
                                writeVariable(state, "PM2_ENDING_LAST_SCROLL_STEP", displacement);
                                writeVariable(state, "PM2_ENDING_PRINT_SCROLL_PHASE", ++phase);
                                writeVariable(state, "PM2_ENDING_PRINT_SCROLL_STEPS",
                                              setting("PM2_ENDING_PRINT_SCROLL_STEPS", 0) + 1);
                                if (interactive_) {
                                    writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", 3);
                                    writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 1);
                                    state.yield = true;
                                    state.repeatOnYield = true;
                                    state.yieldReason = "ENDING.COM frame pacing";
                                    break;
                                }
                            }
                            if (state.yield) break;
                        }
                        const int sourceY = line * kTileHeight;
                        const int destY = kScreenY + std::min(line, 11) * kTileHeight;
                        // The source scores 16 rows of two packed one-plane
                        // bytes at x=column*2, not the number of dark pixels.
                        const int imageScore = endingVramImageScore(
                            sourceView, column * 2, sourceY);
                        const int wait = endingVramImageWaitTicks(imageScore);
                        for (int row = 0; row < kTileHeight; ++row) {
                            for (int px = 0; px < kTileWidth; ++px) {
                                const int sx = column * kTileWidth + px;
                                const auto dst = static_cast<std::size_t>(destY + row) * 640U + kScreenX + sx;
                                const auto color = endingRedPlanePixel(
                                    video_.legacyWritePage().indexedPixels[dst],
                                    endingMonochromePixel(sourceView, sx, sourceY + row));
                                video_.legacyWritePage().indexedPixels[dst] = color;
                                video_.legacyWritePage().alpha[dst] = 255U;
                            }
                        }
                        video_.legacyWritePage().active = true;
                        video_.legacyWritePage().sourceScript = state.sourceScript;
                        video_.legacyWritePage().sourceLine = state.sourceLine;
                        writeVariable(state, "PM2_ENDING_LAST_IMAGE_CHECK_SCORE", imageScore);
                        writeVariable(state, "PM2_ENDING_LAST_GLYPH_WAIT_TICKS", wait);
                        writeVariable(state, "PM2_ENDING_PRINT_CELLS",
                                      setting("PM2_ENDING_PRINT_CELLS", 0) + 1);
                        if (column == 0) {
                            writeVariable(state, "PM2_ENDING_PRINT_SCROLL_PHASE", 0);
                        }
                        writeVariable(state, "PM2_ENDING_ANIM_FRAME", ++frame);
                        if (interactive_) {
                            // Original MAINLP VRM_IMAGE_CHK byte-weighted
                            // 16-row classification selects this delay. Keep
                            // the last cell pending until its TMVEWT interval
                            // ends, just as the source does before returning.
                            writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", wait);
                            writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", wait > 0 ? 1 : 0);
                            state.yield = true;
                            state.repeatOnYield = true;
                            state.yieldReason = "ENDING.COM frame pacing";
                            break;
                        }
                    }
                    if (frame == total && !state.yield) {
                        writeVariable(state, "PM2_ENDING_ANIM_SELECTOR", 0);
                        writeVariable(state, "PM2_ENDING_ANIM_FRAME", 0);
                        writeVariable(state, "PM2_ENDING_PRINT_SCROLL_PHASE", 0);
                        writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", 0);
                        writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 0);
                    }
                    state.bx = 0;
                    break;
                }
                default:
                    // KOSO10 MAINLP returns for unknown AL. Parent BX still
                    // receives EXIT_STATUS (zero for ENDING).
                    break;
                }
                break;
            }
            const auto ensureMainCommandState = [&]() {
                if (readVariable(state, "PM2_MAIN_COMMAND_INITIALIZED") != 0) return;
                writeVariable(state, "PM2_MAIN_COMMAND_INITIALIZED", 1);
                writeVariable(state, "PM2_MAIN_COMMAND_ACTIVE", 0);
                writeVariable(state, "PM2_MAIN_COMMAND_SELECTED", 0);
                for (int index = 0; index < 9; ++index) {
                    writeVariable(state, indexedName("PM2_MAIN_COMMAND_ENABLED", index), 1);
                }
            };
            const bool diskToolImage =
                callIdentity.module == Pc98ChildModule::DiskTool;
            const bool commandPickerDispatch = diskToolImage;

            // MAINLP102N calls WIDCMND_HLT: 1=OFF, 0=ON.
            if (commandPickerDispatch && childCommand == 102) {
                ensureMainCommandState();
                // WIDCMND_HLT: unsigned WORD command >= 9 returns without
                // touching the OFF table. MAINLP leaves EXIT_STATUS intact.
                const auto index = static_cast<std::uint16_t>(state.cx);
                if (index < 9U)
                    writeVariable(state, indexedName("PM2_MAIN_COMMAND_ENABLED", index),
                                  static_cast<std::uint16_t>(state.dx) == 0 ? 1 : 0);
                break;
            }

            if (commandPickerDispatch && childCommand == 101) {
                ensureMainCommandState();
                writeVariable(state, "PM2_MAIN_COMMAND_ACTIVE", 1);
                // WIDCMND_OPEN backs up and paints FXCMND before entering its
                // mouse-selection loop. The host can resume this native call
                // many times, so keep one source-page backing until CLOSE.
                (void)openMainCommandWindow(state);
                if (callIdentity.module == Pc98ChildModule::DiskTool &&
                    callIdentity.debugSnapshot == 55U) {
                    // KOSO11/WIDCMND.ASM WIDCMND_SLCT_DEMO calls XRANDAM
                    // with CX=9, then decrements its 1-based result for BX.
                    constexpr std::int32_t kCommands = 9;
                    const auto selected = sourceRandam(state, kCommands);
                    state.bx = selected - 1;
                    writeVariable(state, "PM2_MAIN_COMMAND_SELECTED", state.bx);
                    writeVariable(state, "PM2_DISK_CHILD_EXIT_STATUS", state.bx);
                    writeVariable(state, "PM2_MAIN_COMMAND_ACTIVE", 0);
                    closeMainCommandWindow();
                } else if (menuSelection_) {
                    const auto selected = *menuSelection_;
                    menuSelection_.reset();
                    if (selected >= 0 && selected < 9 &&
                        readVariable(state, indexedName("PM2_MAIN_COMMAND_ENABLED", selected)) != 0) {
                        state.bx = selected;
                        writeVariable(state, "PM2_MAIN_COMMAND_SELECTED", selected);
                        if (callIdentity.module == Pc98ChildModule::DiskTool) {
                            writeVariable(state, "PM2_DISK_CHILD_EXIT_STATUS", selected);
                        }
                        writeVariable(state, "PM2_MAIN_COMMAND_ACTIVE", 0);
                        closeMainCommandWindow();
                    } else if (interactive_) {
                        // A disabled/out-of-range button cannot complete the
                        // original picker. Stay on the same semantic yield.
                        state.yield = true;
                        state.yieldReason = "MAINLOOP command selection";
                        state.repeatOnYield = true;
                    }
                } else if (interactive_) {
                    state.bx = readVariable(state, "PM2_MAIN_COMMAND_SELECTED");
                    state.yield = true;
                    state.yieldReason = "MAINLOOP command selection";
                    state.repeatOnYield = true;
                } else {
                    state.bx = readVariable(state, "PM2_MAIN_COMMAND_SELECTED");
                    if (callIdentity.module == Pc98ChildModule::DiskTool) {
                        writeVariable(state, "PM2_DISK_CHILD_EXIT_STATUS",
                                      state.bx);
                    }
                    writeVariable(state, "PM2_MAIN_COMMAND_ACTIVE", 0);
                    closeMainCommandWindow();
                }
            } else {
                const auto command = childCommand;
                const bool openingEndingChildCommand =
                    callIdentity.module == Pc98ChildModule::Ending &&
                    command >= 14 && command <= 17;
                if (callIdentity.module != Pc98ChildModule::DiskTool ||
                    openingEndingChildCommand) {
                    if (openingEndingChildCommand) {
                        // KOSO10/MAINLP.ASM MAINLP14N..17N share the child
                        // ABI but are distinct from EECALC's ending selectors.
                        // Do not silently claim that an unported graphic
                        // pattern or scroll ran successfully.
                        switch (command) {
                        case 14: { // OPENTEXT1N: VTXPFC outlined pixel output.
                            const auto text = readEndingEditorText();
                            constexpr std::size_t kVisibleSize = 640U * 400U;
                            // A missing background is the PC-98 black display
                            // plane at startup, not an excuse to skip painting.
                            if (video_.legacyWritePage().indexedPixels.empty() && video_.legacyWritePage().alpha.empty()) {
                                video_.legacyWritePage().indexedPixels.assign(kVisibleSize, 0U);
                                video_.legacyWritePage().alpha.assign(kVisibleSize, 255U);
                            }
                            const auto x = readVariable(state, "PM2_ENDING_TEXT_X");
                            const auto y = readVariable(state, "PM2_ENDING_TEXT_Y");
                            const auto height = readVariable(state, "PM2_ENDING_LINE_HEIGHT");
                            const auto output = dispatchPc98VtxpfcText(
                                text, x, y, height == 0 ? 20 : height,
                                video_.legacyWritePage().indexedPixels,
                                video_.legacyWritePage().alpha,
                                pc98GlyphAtlas_.get());
                            video_.legacyWritePage().active = true;
                            video_.legacyWritePage().sourceScript = state.sourceScript;
                            video_.legacyWritePage().sourceLine = state.sourceLine;
                            writeVariable(state, "PM2_OPENING_OUTLINE_INK_PIXELS",
                                          output.inkPixels);
                            writeVariable(state, "PM2_CODE01_VTXPFC_CALLS",
                                readVariable(state, "PM2_CODE01_VTXPFC_CALLS") +
                                static_cast<std::int32_t>(output.callbackCount));
                            writeStringVariable(state, "PM2_OPENING_CHILD_TEXT", text);
                            writeVariable(state, "PM2_OPENING_TEXT_EMIT_COUNT",
                                          readVariable(state, "PM2_OPENING_TEXT_EMIT_COUNT") + 1);
                            recordTextEvent(ScriptTextEventKind::VisualText, state, 0, text);
                            state.bx = 0;
                            break;
                        }
                        case 15: { // OPEN_T1_CLS: clear ARA009 one-plane page.
                            // KS2TBL/MAINLP bind ARA009 to VVVRAM with a
                            // 47-byte pitch. BOXBLK writes 60 bytes per row,
                            // so the row writes intentionally overlap in this
                            // one shared allocation.
                            constexpr std::uint32_t kBoxWidthBytes = 60U;
                            constexpr std::uint32_t kBoxHeight = 1380U;
                            const auto page = video_.araPlaneView(Pc98Ara::Ara009, 0);
                            for (std::uint32_t row = 0; row < kBoxHeight; ++row) {
                                for (std::uint32_t byteX = 0;
                                     byteX < kBoxWidthBytes; ++byteX) {
                                    page.write(byteX, row, 0U);
                                }
                            }
                            writeVariable(state, "PM2_OPENING_ARA009_CLEARS",
                                          readVariable(state, "PM2_OPENING_ARA009_CLEARS") + 1);
                            state.bx = 0;
                            break;
                        }
                        case 16: { // OPEN_T1_PUT: draw a PT1 record into ARA009 plane zero.
                            // MAINLP.ASM:331-349 calls PT_PATTERN_PUT after
                            // VRAMASSIGN(ARA009, SSGR0). The third argument
                            // (SI) is a record in the currently selected PT bank.
                            constexpr int kHeight = 1380;
                            const auto page = video_.araPlaneView(Pc98Ara::Ara009, 0);
                            const auto* bank = findPatternBank(selectedPatternBank_);
                            if (bank == nullptr || state.si < 0 ||
                                static_cast<std::size_t>(state.si) >= bank->records.size()) {
                                throw Error("OPEN_T1_PUT PT1 record is not loaded");
                            }
                            auto ref = bank->records[static_cast<std::size_t>(state.si)];
                            if (ref.fileIndex >= bank->files.size() ||
                                ref.partIndex >= bank->files[ref.fileIndex].parts.size()) {
                                throw Error("OPEN_T1_PUT PT1 file/part reference invalid");
                            }
                            const auto& file = bank->files[ref.fileIndex];
                            const auto* part = &file.parts[ref.partIndex];
                            const Pt1Part* mask = nullptr;
                            if (part->attribute == Pt1Attribute::Mask) {
                                mask = part;
                                if (ref.partIndex + 1 >= file.parts.size()) {
                                    throw Error("OPEN_T1_PUT mask lacks adjoining image");
                                }
                                part = &file.parts[ref.partIndex + 1];
                                if (part->x != mask->x || part->y != mask->y ||
                                    part->widthBytes != mask->widthBytes ||
                                    part->height != mask->height) {
                                    throw Error("OPEN_T1_PUT mask/image geometry mismatch");
                                }
                            }
                            if (part->attribute != Pt1Attribute::Uncompressed &&
                                part->attribute != Pt1Attribute::Compressed) {
                                throw Error("OPEN_T1_PUT record has no drawable image");
                            }
                            // ARA009 is a single-plane surface. X is in PC-98
                            // VRAM byte columns, not host pixel columns.
                            if (state.cx < 0 ||
                                state.dx < 0 || state.dx >= kHeight) {
                                throw Error("OPEN_T1_PUT destination outside ARA009");
                            }
                            const auto destination = toGraphPixelPoint(
                                {state.cx, state.dx});
                            if (!destination) {
                                throw Error("OPEN_T1_PUT destination exceeds graph pixel range");
                            }
                            const int dstXBytes = static_cast<int>(state.cx);
                            const int dstY = destination->yScanline;
                            const int width = static_cast<int>(part->widthBytes) * 8;
                            const int height = static_cast<int>(part->height);
                            if (width <= 0 || height <= 0 || dstY + height > kHeight ||
                                !pt1ImagePixelAt(*part, 0U, 0U)) {
                                throw Error("OPEN_T1_PUT source/destination is out of bounds");
                            }
                            const auto lastByteX = static_cast<std::uint64_t>(dstXBytes) +
                                                   part->widthBytes - 1U;
                            if (lastByteX > std::numeric_limits<std::uint32_t>::max()) {
                                throw Error("OPEN_T1_PUT destination byte coordinate overflow");
                            }
                            (void)page.byteOffset(static_cast<std::uint32_t>(lastByteX),
                                                  static_cast<std::uint32_t>(dstY + height - 1));
                            std::int32_t changed = 0;
                            for (int row = 0; row < height; ++row) {
                                for (int col = 0; col < width; ++col) {
                                    const auto sourcePixel = pt1ImagePixelAt(
                                        *part, static_cast<std::size_t>(col),
                                        static_cast<std::size_t>(row));
                                    if (!sourcePixel) {
                                        throw Error("OPEN_T1_PUT source plane read failed");
                                    }
                                    // PT_PATTERN_PUT affects the selected first
                                    // bitplane, not all four palette planes.
                                    const auto bit = (*sourcePixel & 1U) != 0U;
                                    const auto targetByteX = static_cast<std::uint32_t>(
                                        dstXBytes + col / 8);
                                    const auto targetMask = static_cast<std::uint8_t>(
                                        0x80U >> (col & 7));
                                    const auto previousByte = page.read(
                                        targetByteX, static_cast<std::uint32_t>(dstY + row));
                                    auto nextByte = previousByte;
                                    if (mask != nullptr) {
                                        const auto preserve = pt1MaskKeepsDestinationAt(
                                            *mask, static_cast<std::size_t>(col),
                                            static_cast<std::size_t>(row));
                                        if (!preserve) {
                                            throw Error("OPEN_T1_PUT mask source read failed");
                                        }
                                        if (!*preserve) {
                                            nextByte = static_cast<std::uint8_t>(
                                                nextByte & ~targetMask);
                                        }
                                        if (bit) {
                                            nextByte = static_cast<std::uint8_t>(
                                                nextByte | targetMask);
                                        }
                                    } else {
                                        nextByte = bit
                                            ? static_cast<std::uint8_t>(nextByte | targetMask)
                                            : static_cast<std::uint8_t>(nextByte & ~targetMask);
                                    }
                                    if ((previousByte & targetMask) !=
                                        (nextByte & targetMask)) {
                                        ++changed;
                                    }
                                    page.write(targetByteX,
                                               static_cast<std::uint32_t>(dstY + row),
                                               nextByte);
                                }
                            }
                            writeVariable(state, "PM2_OPENING_PATTERN_PUT_COUNT",
                                readVariable(state, "PM2_OPENING_PATTERN_PUT_COUNT") + 1);
                            writeVariable(state, "PM2_OPENING_PATTERN_LAST_RECORD", state.si);
                            writeVariable(state, "PM2_OPENING_PATTERN_CHANGED_PIXELS", changed);
                            state.bx = 0;
                            break;
                        }
                        case 17: { // OPEN_T1_SCROL: ARA009 to visible VRAM.
                            // Source MAINLP.ASM:356-377 establishes the source
                            // and destination planes, then calls VRMSCROLL.
                            // The shared scroll parameters are set by PARC(2,9/10).
                            constexpr int kSourceWidthBytes = 47;
                            constexpr int kSourceHeight = 1380;
                            const auto page = video_.araPlaneView(Pc98Ara::Ara009, 0);
                            const auto setting = [&](std::string_view name, int fallback) {
                                const auto key = std::string(name);
                                return runtime_.numericVariables().contains(key)
                                    ? readVariable(state, key) : fallback;
                            };
                            const int xBytes = setting("PM2_ENDING_SCROLL_X_BYTES", 10);
                            const int y = setting("PM2_ENDING_SCROLL_Y", 140);
                            const int widthBytes = setting("PM2_ENDING_SCROLL_WIDTH_BYTES", 60);
                            const int height = setting("PM2_ENDING_SCROLL_HEIGHT", 200);
                            const int count = setting("PM2_ENDING_SCROLL_COUNT", 100);
                            const int step = setting("PM2_ENDING_SCROLL_STEP", 2);
                            const int wait = setting("PM2_ENDING_SCROLL_WAIT", 4);
                            if (xBytes < 0 || xBytes >= 80 ||
                                widthBytes <= 0 || widthBytes > 60 ||
                                widthBytes > 80 - xBytes || y < 0 || y >= 400 ||
                                height <= 0 || height > 400 - y || count < 1 ||
                                step < 1 || wait < 0 ||
                                static_cast<std::int64_t>(count - 1) * step + height > kSourceHeight ||
                                video_.legacyWritePage().indexedPixels.size() != 640U * 400U ||
                                video_.legacyWritePage().alpha.size() != 640U * 400U) {
                                throw Error("OPEN_T1_SCROL out-of-bounds VRMSCROLL parameters");
                            }
                            if (page.strideBytes() !=
                                static_cast<std::uint32_t>(kSourceWidthBytes)) {
                                throw Error("OPEN_T1_SCROL ARA009 pitch differs from source table");
                            }
                            const auto lastSourceRow = static_cast<std::uint32_t>(
                                static_cast<std::int64_t>(count - 1) * step + height - 1);
                            (void)page.byteOffset(static_cast<std::uint32_t>(widthBytes - 1),
                                                  lastSourceRow);
                            const auto scrollOrigin = toGraphPixelPoint({xBytes, y});
                            const auto scrollWidth = toGraphPixelPoint({widthBytes, 0});
                            if (!scrollOrigin || !scrollWidth) {
                                throw Error("OPEN_T1_SCROL graph-byte range overflow");
                            }
                            int frame = setting("PM2_OPENING_SCROLL_FRAME", 0);
                            if (frame < 0 || frame > count) {
                                throw Error("OPEN_T1_SCROL invalid resume frame");
                            }
                            if (hostWaitResumeNative_ == "PARC") {
                                hostWaitResumeNative_.clear();
                            }
                            if (interactive_ && frame > 0 &&
                                       readVariable(state, "PM2_VSYNC_MAIN_REMAINING") > 0) {
                                state.yield = true;
                                state.repeatOnYield = true;
                                state.yieldReason = "OPENING.COM frame pacing";
                                break;
                            }
                            while (frame < count) {
                                std::int32_t changed = setting("PM2_OPENING_SCROLL_CHANGED_PIXELS", 0);
                                // MOV1VR writes one plane. Claim the write page once,
                                // not twice per pixel (each claim bumps its revision).
                                auto& target = video_.legacyWritePage();
                                for (int row = 0; row < height; ++row) {
                                    const auto sourceY = static_cast<std::uint32_t>(
                                        frame * step + row);
                                    for (int byteX = 0; byteX < widthBytes; ++byteX) {
                                        const auto sourceByte = page.read(
                                            static_cast<std::uint32_t>(byteX), sourceY);
                                        const auto destinationPixelX =
                                            static_cast<std::uint32_t>(
                                                scrollOrigin->xPixels + byteX * 8);
                                        const auto destinationPixelY =
                                            static_cast<std::uint32_t>(
                                                scrollOrigin->yScanline + row);
                                        for (std::uint32_t dot = 0; dot < 8U; ++dot) {
                                            const auto bit = static_cast<std::uint8_t>(
                                                0x80U >> dot);
                                            const auto at = static_cast<std::size_t>(
                                                destinationPixelY) * 640U +
                                                destinationPixelX + dot;
                                            const auto previous =
                                                target.indexedPixels[at];
                                            const auto next = (sourceByte & bit) != 0U
                                                ? static_cast<std::uint8_t>(previous | 0x08U)
                                                : static_cast<std::uint8_t>(previous & 0xf7U);
                                            if (previous != next &&
                                                changed < std::numeric_limits<std::int32_t>::max()) {
                                                ++changed;
                                            }
                                            target.indexedPixels[at] = next;
                                            target.alpha[at] = 255;
                                        }
                                    }
                                }
                                target.active = true;
                                target.sourceScript = state.sourceScript;
                                target.sourceLine = state.sourceLine;
                                writeVariable(state, "PM2_OPENING_SCROLL_CHANGED_PIXELS", changed);
                                writeVariable(state, "PM2_OPENING_SCROLL_FRAMES_COPIED",
                                              setting("PM2_OPENING_SCROLL_FRAMES_COPIED", 0) + 1);
                                writeVariable(state, "PM2_OPENING_SCROLL_FRAME", ++frame);
                                // VRMSCROLL waits after every copy, including
                                // the last iteration, before it returns.
                                if (interactive_ && wait > 0) {
                                    writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", wait);
                                    writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 1);
                                    state.yield = true;
                                    state.repeatOnYield = true;
                                    state.yieldReason = "OPENING.COM frame pacing";
                                    break;
                                }
                            }
                            if (frame == count && !state.yield) {
                                writeVariable(state, "PM2_OPENING_SCROLL_FRAME", 0);
                                writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", 0);
                                writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 0);
                            }
                            state.bx = 0;
                            break;
                        }
                        default:
                            // Do not acknowledge a missing OPENING.COM service:
                            // otherwise PM-BASIC advances without the required
                            // child ASM graphics/side-effects and records PASS.
                            writeVariable(state, "PM2_OPENING_CHILD_UNIMPLEMENTED_CALLS",
                                readVariable(state, "PM2_OPENING_CHILD_UNIMPLEMENTED_CALLS") + 1);
                            throw Error("unimplemented OPENING.COM PARC(2) selector " +
                                        std::to_string(command));
                        }
                        break;
                    }
                    throw Error("PARC(2) child COM not loaded (selector " +
                                std::to_string(command) + ")");
                }
                if (command == 201 || command == 202 || command == 203) {
                    throw Error("unsupported PARC(2) DSKTOOL physical media selector " +
                                std::to_string(command));
                }
                auto diskBank=[&](int bank){selectedPatternBank_=bank;video_.legacyWritePage().selectedBank=bank;writeVariable(state,"PM2_PTBK_BANK",bank);};
                auto drawDisk=[&](int op,int slot=0){drawDiskSourceCommand(video_.legacyWritePage(),snapshot().disk,op,slot,pc98GlyphAtlas_.get(),pc98VisualCatalog_.get());};
                switch (command) {
                case 1: // DSKTOOL_ALLINIT
                    // The child image load already initializes the shared
                    // disk presentation. Mirror the source WIDCMND table's
                    // all-enabled initial state when ALLINIT is called.
                    ensureMainCommandState();
                    state.bx = 0;
                    break;
                case 2: { // DSKTOOL_OPEN: WIDAREA_BACK before side height update
                    patternDrawTarget_=false;diskBank(0);clearPattern(state);int record=-1;
                    const int sideBackup=readVariable(state,"PM2_DISK_SIDE_BACKUP_HEIGHT");
                    if(!captureWindowBankRect(state,0,1,146,45,251,record)||!captureWindowBankRect(state,0,47,146,16,sideBackup>0?sideBackup:67,record))throw Error("WIDDATSL WIDAREA_BACK failed");
                    writeVariable(state,"PM2_DISK_SIDE_BACKUP_HEIGHT",readVariable(state,"PM2_DISK_SIDE_LINES")*20+29);
                    writeVariable(state, "PM2_DISK_OPEN", 1);
                    writeVariable(state, "PM2_DISK_LAST_SELECTION", -1);
                    writeVariable(state,"PM2_DISK_CURSOR_SELECTION",-1);drawDisk(2);
                    state.bx = 0;
                    break;
                }
                case 3: // DSKTOOL_CLOSE
                    patternDrawTarget_=false;diskBank(0);putLiveBackupSlot(state,0,0);putLiveBackupSlot(state,0,1);
                    writeVariable(state, "PM2_DISK_OPEN", 0);
                    writeVariable(state,"PM2_DISK_CURSOR_SELECTION",-1);
                    state.bx = 0;
                    break;
                case 4: { // DSKTOOL_ITEM_SET
                    const auto slot = state.cx;
                    if (slot >= 1 && slot <= 10) {
                        // Read the full parent record before publishing any
                        // fields for the slot.
                        auto nameBuffer = readChildField(state.es, 40);
                        const auto occupied = state.dx != 0;
                        writeVariable(state, indexedName("PM2_DISK_SLOT_OCCUPIED", slot),
                                      occupied ? 1 : 0);
                        writeVariable(state, indexedName("PM2_DISK_SLOT_YEAR", slot),
                                      state.dx);
                        writeVariable(state, indexedName("PM2_DISK_SLOT_MONTH", slot),
                                      state.si);
                        writeVariable(state, indexedName("PM2_DISK_SLOT_WEEK", slot),
                                      state.di);
                        writeVariable(state, indexedName("PM2_DISK_SLOT_DAY", slot),
                                      state.bp);
                        // WIDDTSLC_PARASET copies both 20-byte name fields.
                        // Retain the raw record for EDIT_GIRL_NAME rendering.
                        writeStringVariable(state, indexedName("PM2_DISK_SLOT_NAME", slot),
                                            std::move(nameBuffer));
                    }
                    state.bx = 0;
                    break;
                }
                case 5: // DSKTOOL_ITEM_SHOW
                    if (state.cx >= 1 && state.cx <= 10) {
                        writeVariable(
                            state, indexedName("PM2_DISK_SLOT_DISPLAYED", state.cx), 1);
                        // SCNSYUGO's DSKTOOLREAD first prints the transient
                        // "diskcheck......" message with PARC(2,8), then
                        // PARC(2,4/5) redraws this row. WIDDTSLC_PARASHOW
                        // clears the row before drawing its date/name (or an
                        // empty row), so the progress message cannot persist.
                        writeStringVariable(
                            state, indexedName("PM2_DISK_SLOT_MESSAGE", state.cx),
                            {});
                        if(readVariable(state,"PM2_DISK_OPEN"))drawDisk(5,state.cx);
                    }
                    state.bx = 0;
                    break;
                case 6: // DSKTOOL_HEADER_SET
                    // WIDDTSLC_HEADER copies 6/20/20 bytes from BX/CX/DX
                    // (parent CX/DX/SI), even for register-only calls.
                    {
                        const std::array<std::string, 3> fields{
                            readChildField(state.cx, 6), readChildField(state.dx, 20),
                            readChildField(state.si, 20)};
                        for (std::size_t i = 0; i < fields.size(); ++i) {
                            writeStringVariable(state, indexedName("PM2_DISK_HEADER_RAW", i), fields[i]);
                            writeStringVariable(state, indexedName("PM2_DISK_HEADER", i),
                                                visibleChildField(fields[i]));
                        }
                    }
                    if(readVariable(state,"PM2_DISK_OPEN"))drawDisk(6);
                    state.bx = 0;
                    break;
                case 7: { // DSKTOOL_SELECT
                    std::int32_t selected = -1;
                    bool supplied = false;
                    const bool demo = callIdentity.module == Pc98ChildModule::DiskTool &&
                        callIdentity.debugSnapshot == 55U;
                    if (demo) {
                        // WIDDATSL.ASM WIDDTSLC_SLCT_DEMO returns AX=-1;
                        // DSKTOOL's PARC(2,7) contract exposes the selection
                        // through BX. Do not enter the mouse selector or use
                        // an injected host choice in this child demo mode.
                        supplied = true;
                    } else if (!dialogSelections_.empty()) {
                        selected = dialogSelections_.front();
                        dialogSelections_.pop_front();
                        supplied = true;
                    } else if (dialogSelection_) {
                        selected = *dialogSelection_;
                        dialogSelection_.reset();
                        supplied = true;
                    }
                    const auto sideMenuLines = static_cast<std::uint16_t>(
                        readVariable(state, "PM2_DISK_SIDE_LINES"));
                    const auto maxSelectableSlot = static_cast<std::uint16_t>(10U + sideMenuLines);
                    if (selected < -1 || selected == 0 || selected > maxSelectableSlot) {
                        supplied = false;
                        selected = -1;
                    }
                    if (!supplied && interactive_) {
                        state.yield = true;
                        state.yieldReason = "DSKTOOL slot selection";
                        state.repeatOnYield = true;
                        break;
                    }
                    // Demo returns before DTSLC_MAIN/CURSOLE_PUT.
                    if (!demo) updateDiskCursor(state,selected);
                    writeVariable(state, "PM2_DISK_LAST_SELECTION", selected);
                    writeVariable(state, "PM2_DISK_CHILD_EXIT_STATUS", selected);
                    state.bx = selected;
                    break;
                }
                case 8: { // DSKTOOL_MESSAGE_SET
                    const auto slot = state.cx;
                    const auto rawMessage = readChildField(state.dx, 40);
                    writeStringVariable(state, "PM2_DISK_MESSAGE_RAW", rawMessage);
                    const auto message = visibleChildField(rawMessage);
                    if (slot >= 1 && slot <= 10) {
                        writeStringVariable(
                            state, indexedName("PM2_DISK_SLOT_MESSAGE", slot), message);
                    } else if (slot == 11) {
                        writeStringVariable(state, "PM2_DISK_SIDE_MESSAGE", message);
                    } else if(slot>=12&&slot<=21) {
                        writeStringVariable(state,indexedName("PM2_DISK_SIDE_MESSAGE",slot),message);
                    }
                    if(readVariable(state,"PM2_DISK_OPEN"))drawDisk(8,slot);
                    state.bx = 0;
                    break;
                }
                case 9: // DSKTOOL_SIDE_MENU_LINES
                    writeVariable(state, "PM2_DISK_SIDE_LINES", std::clamp<int>(state.cx,0,Pc98SaveLoadLayout::maxSideMenuLines));
                    state.bx = 0;
                    break;
                default:
                    // KOSO11/MAINLP.ASM returns directly when AL matches no
                    // selector. The parent still reads the unchanged child
                    // image's EXIT_STATUS word.
                    break;
                }
            }
            } while (false);
            if (!state.yield) {
                if (callIdentity.module == Pc98ChildModule::DiskTool)
                    applyPc98ChildRunResult(diskExitStatus(), state);
                else if (callIdentity.module == Pc98ChildModule::Ending)
                    applyPc98ChildRunResult(0, state);
            }
            break;
        }
        case 3: { // source PARC_BUFFER_ADRS -> BUFFER_ADRS_SET
            // BUFFER_ADRS_SET compares AL, not the full selector WORD. On a
            // miss it leaves local DX:DI untouched; PARC then copies DX to ES.
            const auto selector = static_cast<std::uint8_t>(
                static_cast<std::uint16_t>(state.bx));
            if (selector == 1U) {
                const auto address = guestBuffers_.visualTextAddress();
                state.di = address.offset;
                state.es = address.segment;
                const auto text = guestBuffers_.visualTextAt(
                    address.segment, address.offset);
                const auto mapped = text.value_or(std::string{});
                writeStringVariable(state, "PM2_PARC_MAPPED_VISUAL_TEXT", mapped);
                writeVariable(state, "PM2_PARC_VISUAL_BUFFER_LENGTH",
                              static_cast<std::int32_t>(mapped.size()));
            } else {
                state.es = state.dx;
            }
            break;
        }
        case 4: { // timer/key poll
            const auto keyTen = hostInput_.readKeyTen();
            // TMVCK2 corresponds to PM-BASIC TIMER1. A host wakeup is not
            // a source key or proof that VSYNC2 has expired.
            if (hostWaitResumeNative_ == "PARC") hostWaitResumeNative_.clear();
            if (interactive_ && keyTen.special != 3 && keyTen.special != 4 &&
                (readVariable(state, "PM2_TIMER1_REMAINING") > 0 ||
                 (openingPresentationSync_ && currentProgram_ == "OPENING.TXT" &&
                  !state.retryingPendingCall)) &&
                !pc98KeyInputRequested_) {
                state.yield = true;
                state.yieldReason = "PC-98 timer/key poll";
                state.repeatOnYield = true;
                break;
            }
            const bool hostPlus = std::exchange(pc98KeyInputRequested_, false);
            bool returnedForInput = false;
            if (keyTen.special == 3) {
                state.ax = 1;
                returnedForInput = true;
            } else if (keyTen.special == 4) {
                state.ax = 2;
                returnedForInput = true;
            } else if (hostPlus) {
                state.ax = 1;
                returnedForInput = true;
            } else {
                state.ax = 0;
            }
            // Source PARC_WAIT1_AND_KEY exits directly for PLUS/ESC. It only
            // calls TMVCK2 when neither key is down, so an input return leaves
            // the running source timer intact; the host clock keeps advancing
            // it after this native call returns.
            if (!returnedForInput) {
                writeVariable(state, "PM2_TIMER1_REMAINING", 0);
                writeVariable(state, "PM2_TIMER1_ACTIVE", 0);
            }
            if (!returnedForInput)
                writeVariable(state, "PM2_TIMER1_CHECKS",
                              readVariable(state, "PM2_TIMER1_CHECKS") + 1);
            writeVariable(state, "PM2_PARC_TIMER_KEY_POLL_COUNT",
                          readVariable(state, "PM2_PARC_TIMER_KEY_POLL_COUNT") + 1);
            break;
        }
        case 5: // M_SOUNDBORD_CHECK writes both resident flags before REG_AX/BX.
            state.ax = sourceAudioCapabilities_.fmReady ? 1 : 0;
            state.bx = sourceAudioCapabilities_.midiReady() ? 1 : 0;
            writeVariable(state, "FLAG_FM_BORD", state.ax);
            writeVariable(state, "FLAG_MIDI_BORD", state.bx);
            break;
        case 6: // EMS probe
            state.ax = 0;
            break;
        case 7: // original PARC_FLAG_MIDI_ENA is a void no-op.
            break;
        case 8: // EMS allocation in old branches
            writeVariable(state, "FLAG_EMS_ALLLOAD", state.bx);
            // PARC_FLAG_EMS_ALLLOAD does not publish REG_AX.
            break;
        case 9:
        {
            const auto keyTen = hostInput_.readKeyTen();
            state.ax = keyTen.number;
            // --debug only substitutes the HELP gate of the original shop.
            // Do not inject a global key or change any other PARC(9) caller.
            state.bx = developerShopsEnabled_ && state.sourceScript == "KAIMONO.TXT"
                ? 1 : keyTen.special;
            break;
        }
        case 10: // retail EESTAF.TXT:61 mouse-button wait
            // The original helper blocks until a mouse button is pressed.
            // In an interactive SDL host, yield and retry only after the
            // frontend explicitly resumes the PARC wait. Never treat this as
            // a generic timer probe (PARC(4)) or silently acknowledge it.
            if (interactive_ && hostWaitResumeNative_ != "PARC") {
                const auto& mouse = hostInput_.mouseState();
                if (!mouse.leftDown() && !mouse.rightDown()) {
                    state.yield = true;
                    state.repeatOnYield = true;
                    state.yieldReason = "PC-98 mouse-button wait (PARC 10)";
                    break;
                }
            }
            if (hostWaitResumeNative_ == "PARC") hostWaitResumeNative_.clear();
            writeVariable(state, "PM2_PARC_MOUSE_WAIT_COUNT",
                          readVariable(state, "PM2_PARC_MOUSE_WAIT_COUNT") + 1);
            // PARC_MOUSE_WAIT is void; the real wrapper does not publish AX.
            break;
        default:
            // Unrecognized AL returns immediately in the original dispatcher.
            break;
        }
    });

}

// WIDDATSL CURSOLE_PUT: restore old bank-1 rectangle, capture and draw new.
void Pc98ScriptSession::updateDiskCursor(PmBasicAbiState& state,int selection) {
    if(!readVariable(state,"PM2_DISK_OPEN"))return;
    if(selection<1||selection>10+readVariable(state,"PM2_DISK_SIDE_LINES"))selection=-1;
    const int previous=readVariable(state,"PM2_DISK_CURSOR_SELECTION");
    if(previous==selection)return;
    auto bank=[&](int n){selectedPatternBank_=n;video_.legacyWritePage().selectedBank=n;writeVariable(state,"PM2_PTBK_BANK",n);};
    bank(1);
    if(previous>0)putLiveBackupSlot(state,1,0);
    if(selection>0){
        const bool side=selection>10;
        const auto pos=side?Pc98SaveLoadLayout::sideCursorOrigin(selection):Pc98SaveLoadLayout::slotCursorOrigin(selection);
        clearPattern(state);int record=-1;
        if(!captureWindowBankRect(state,1,pos.xBytes-1,pos.yScanline,side?16:44,30,record)){bank(0);throw Error("WIDDATSL CURSOLE_BACK failed");}
        drawDiskSourceCommand(video_.legacyWritePage(),snapshot().disk,7,selection,pc98GlyphAtlas_.get(),pc98VisualCatalog_.get());
    }
    bank(0);writeVariable(state,"PM2_DISK_CURSOR_SELECTION",selection);
}

} // namespace pm2
