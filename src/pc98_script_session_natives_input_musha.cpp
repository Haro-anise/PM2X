#include "pc98_script_session_shared.hpp"
#include "pm2/pc98_selector_options.hpp"

namespace pm2 {

void Pc98ScriptSession::registerNativesInputAndMusha() {
    nativeApi_.registerFunction("KEYRET", [this](PmBasicAbiState& state) {
        const auto keys = hostInput_.readKeyReturn();
        state.ax = keys.returnKey;
        state.bx = keys.functionKey;
    });

    nativeApi_.registerFunction("KEYTEN", [this](PmBasicAbiState& state) {
        const auto keys = hostInput_.readKeyTen();
        state.ax = keys.number;
        state.bx = keys.special;
    });

    // V98KEYTRG/KEYONCHK scan in matrix byte order, preserving the
    // first matching index and the remaining LOOP counter in BX/CX.
    const auto keyScanRegisters = [this](PmBasicAbiState& state) {
        const auto& matrix = hostInput_.keyTable();
        int index = 0;
        while (index < 16 && (matrix[static_cast<std::size_t>(index)] & 0x3fU) == 0U)
            ++index;
        state.bx = index;
        state.cx = 16 - index;
        return index < 16;
    };
    nativeApi_.registerFunction("KEYTRG", [keyScanRegisters](PmBasicAbiState& state) {
        state.ax = keyScanRegisters(state) ? 1 : -1;
    });

    nativeApi_.registerFunction("KEYOFW", [this](PmBasicAbiState& state) {
        if (!hostInput_.keyTrigger()) {
            // KEYOFFCHK completes five clean scans; BX=16,CX=0,DX=1.
            state.bx = 16; state.cx = 0; state.dx = 1;
            if (hostWaitResumeNative_ == "KEYOFW")
                hostWaitResumeNative_.clear();
            return;
        }
        state.yield = true;
        state.repeatOnYield = true;
        state.yieldReason = "PC-98 keyboard release wait";
    });

    nativeApi_.registerFunction("KEYANY", [this, keyScanRegisters](PmBasicAbiState& state) {
        const bool keyDown = hostInput_.keyTrigger();
        if (hostWaitResumeNative_ != "KEYANY" ||
            keyAnyWaitPhase_ == KeyAnyWaitPhase::None) {
            keyAnyWaitPhase_ = keyDown ? KeyAnyWaitPhase::AwaitRelease
                                       : KeyAnyWaitPhase::AwaitPress;
        }
        if (keyAnyWaitPhase_ == KeyAnyWaitPhase::AwaitRelease && !keyDown)
            keyAnyWaitPhase_ = KeyAnyWaitPhase::AwaitPress;
        if (keyAnyWaitPhase_ == KeyAnyWaitPhase::AwaitPress && keyDown) {
            keyAnyWaitPhase_ = KeyAnyWaitPhase::None;
            (void)keyScanRegisters(state);
            state.dx = 1; // final KEYOFFCHK iteration
            hostWaitResumeNative_.clear();
            return;
        }
        state.yield = true;
        state.repeatOnYield = true;
        state.yieldReason = "PC-98 key release-then-press wait";
    });

    nativeApi_.registerFunction("KEYHLT", [this](PmBasicAbiState& state) {
        // V98KEYHLT AX=1 enables keyboard-mouse movement/buttons; all other
        // values disable only that virtual input source, not physical mouse.
        hostInput_.setKeyboardMouseEnabled(state.ax == 1);
        state.dx = 0x0101; // KEYHLT passes released DH/DL to MUSSTB
    });

    const auto setKeyboardScanning = [this](bool enabled) {
        if (enabled) hostInput_.startKeyboard();
        else hostInput_.stopKeyboard();
        tickScheduler_.setKeyTable(hostInput_.keyTable());
    };
    nativeApi_.registerFunction("KYBSRT", [setKeyboardScanning](PmBasicAbiState&) {
        setKeyboardScanning(true);
    });
    nativeApi_.registerFunction("KYBCNT", [setKeyboardScanning](PmBasicAbiState&) {
        setKeyboardScanning(true);
    });
    nativeApi_.registerFunction("KYBSTP", [setKeyboardScanning](PmBasicAbiState&) {
        setKeyboardScanning(false);
    });
    nativeApi_.registerFunction("KYBEND", [setKeyboardScanning](PmBasicAbiState&) {
        setKeyboardScanning(false);
    });
    // V98KYBONS/OFS only toggle STOPKEY_FLAG. The host bridge reads this
    // setting together with the source STOP matrix bit; PC-98 IRQ redirection
    // and INT 1Bh floppy checks remain owned by the original hardware path.
    nativeApi_.registerFunction("KYBONS", [this](PmBasicAbiState&) {
        hostInput_.setStopKeyEnabled(true);
    });
    nativeApi_.registerFunction("KYBOFS", [this](PmBasicAbiState&) {
        hostInput_.setStopKeyEnabled(false);
    });

    nativeApi_.registerFunction("MUSDSP", [this](PmBasicAbiState& state) {
        hostInput_.clearMouseDirection();
        // V98MUSDSP leaves AX/BX containing the current coordinate.
        state.ax = hostInput_.mouseState().x;
        state.bx = hostInput_.mouseState().y;
    });

    nativeApi_.registerFunction("MUSINI", [this](PmBasicAbiState&) {
        // The PC-98 routine installs the mouse vector and programs the 8255.
        // The host owns those devices, so re-enable sampling of host mouse
        // events without resetting the source cursor or keyboard-mouse timer.
        hostInput_.startPhysicalMouse();
    });

    nativeApi_.registerFunction("MUSSTP", [this](PmBasicAbiState&) {
        // V98MUSSTP masks the physical mouse interrupt and disables its timer.
        // The independent V-SYNC keyboard-mouse path continues to tick.
        hostInput_.stopPhysicalMouse();
    });

    nativeApi_.registerFunction("MUSSET", [this](PmBasicAbiState& state) {
        // V98MUSSET stores AX/BX directly and does not update direction state.
        hostInput_.setMouseCoordinates(state.ax, state.bx);
    });

    nativeApi_.registerFunction("MUSAREA", [this](PmBasicAbiState& state) {
        // VMOUSE.MUSAREA stores the four bounds, reads MUSRED, clamps AX/BX
        // minimum-first then maximum, and commits them through MUSSET.
        hostInput_.setMouseArea(state.ax, state.bx, state.cx, state.dx);
        const auto& mouse = hostInput_.mouseState();
        state.ax = mouse.x;
        state.bx = mouse.y;
        const auto dh = mouse.leftDown() ? 0 : 1;
        const auto dl = mouse.rightDown() ? 0 : 1;
        state.dx = (dh << 8) | dl;
    });

    nativeApi_.registerFunction("MUSWAT", [this](PmBasicAbiState& state) {
        // V98MUSWAT synchronously polls released buttons, not display frames.
        const auto& mouse = hostInput_.mouseState();
        state.ax = mouse.x;
        state.bx = mouse.y;
        state.dx = ((mouse.leftDown() ? 0 : 1) << 8) |
                   (mouse.rightDown() ? 0 : 1);
        writeVariable(state, "PM2_MUSWAT_SAMPLE_COUNT", 0);
        // Original V98MUSWAT loops five consecutive released reads within
        // one call. The host event thread owns the snapshot; no SDL frame
        // is elapsed between those reads. A held sample suspends the call.
        int releasedPolls = 0;
        for (int poll = 0; poll < 5; ++poll) {
            const auto& sample = hostInput_.mouseState();
            if (sample.leftDown() || sample.rightDown()) {
                break;
            }
            ++releasedPolls;
        }
        writeVariable(state, "PM2_MUSWAT_SAMPLE_COUNT", releasedPolls);
        if (!interactive_ || releasedPolls == 5) {
            if (hostWaitResumeNative_ == "MUSWAT") hostWaitResumeNative_.clear();
            state.cx = 0;
            return;
        }
        state.yield = true;
        state.repeatOnYield = true;
        state.yieldReason = "PC-98 stable button release polling";
    });

    nativeApi_.registerFunction("MUSRED", [this](PmBasicAbiState& state) {
        const auto& mouse = hostInput_.mouseState();
        state.ax = mouse.x;
        state.bx = mouse.y;
        const auto dh = mouse.leftDown() ? 0 : 1;
        const auto dl = mouse.rightDown() ? 0 : 1;
        state.dx = (dh << 8) | dl;
    });

    nativeApi_.registerFunction("MUSWRD", [this](PmBasicAbiState& state) {
        const auto& mouse = hostInput_.mouseState();
        const auto buttons = hostInput_.readDelayedMouseButtons();
        state.ax = mouse.x;
        state.bx = mouse.y;
        const auto dh = buttons.leftDown ? 0 : 1;
        const auto dl = buttons.rightDown ? 0 : 1;
        state.dx = (dh << 8) | dl;
    });

    nativeApi_.registerFunction("MUSSTB", [this](PmBasicAbiState& state) {
        const auto buttons = static_cast<std::uint32_t>(state.dx);
        const auto dh = (buttons >> 8U) & 0xffU;
        const auto dl = buttons & 0xffU;
        hostInput_.setKeyboardMouseButtons(dh == 0U, dl == 0U);
    });

    nativeApi_.registerFunction("MUSSHT", [this](PmBasicAbiState& state) {
        const auto& mouse = hostInput_.mouseState();
        const auto sampled = hostInput_.readLatchedMouseButtons();
        const auto buttons = hostInput_.delayMouseButtons(sampled);
        state.ax = mouse.x;
        state.bx = mouse.y;
        const auto dh = buttons.leftDown ? 0 : 1;
        const auto dl = buttons.rightDown ? 0 : 1;
        state.dx = (dh << 8) | dl;
    });

    // VIEW_DRAW calls PUT_VIEW_ANIME on each draw. VRAM98START saves and
    // restores ANIME_CNT around its initial draw. Track that counter in the
    // checkpointed VM state; the map words themselves must never be mutated.
    const auto drawMusha = [this](PmBasicAbiState& state, bool preserveCounter,
                                  bool backgroundOnly = false) {
        auto presentation = make_musha_presentation_state(mushaRuntime_);
        const auto counter = (readVariable(state, "PM2_MUSHA_BG_ANIME_COUNT") + 1) & 3;
        presentation.alternate_background = counter == 3 || counter == 0;
        if (backgroundOnly) presentation.girl_visible = false;
        // VIEWMAP::MAP_EFC_TO_HOLE shifts GIRL_AN_TBL down one
        // 16-pixel row after each of four TIME_ANIME1 waits.
        MushaMapResources effectResources;
        const auto& field = mushaRuntime_.state();
        if (field.active_effect == 1 && field.effect_step > 0 &&
            presentation.resources != nullptr &&
            presentation.resources->banks[5].size() == 16384U) {
            effectResources = *presentation.resources;
            auto& bank = effectResources.banks[5];
            const auto original = bank;
            const int first = static_cast<int>(field.direction) * 4 +
                              (field.girl_animation_phase & 1) * 2;
            for (int row = 0; row < 3; ++row) {
                for (int column = 0; column < 2; ++column) {
                    const int target = first + row * 16 + column;
                    const int sourceRow = row - field.effect_step;
                    for (const int maskOffset : {0, 48}) {
                        const auto destination = bank.begin() + (target + maskOffset) * 128;
                        if (sourceRow < 0) {
                            std::fill_n(destination, 128, maskOffset == 0 ? 0 : 255);
                        } else {
                            const int source = first + sourceRow * 16 + column + maskOffset;
                            std::copy_n(original.begin() + source * 128, 128, destination);
                        }
                    }
                }
            }
            presentation.resources = &effectResources;
        }
        std::string error;
        if (!Pc98VideoMusha::rasterizeViewport(video_.legacyWritePage(), presentation,
                state.sourceScript, state.sourceLine, error))
            throw Error("WWMUSYA VIEW_DRAW raster failed: " + error);
        if (!preserveCounter) writeVariable(state, "PM2_MUSHA_BG_ANIME_COUNT", counter);
    };
    const auto select = [this, drawMusha](PmBasicAbiState& state, bool textMode, bool mapMode = false) {
        // BBC_SLCTX brackets BBC_SLCT with the resident right-button lock.
        // Preserve it across a host yield; clear it only when the call returns.
        if (textMode && !mapMode)
            writeVariable(state, "FLAG_LEFT_BOTTON_DISABLE", 1);
        if (!closeMushaDirectionPanel(state)) return;
        // BBC_SLCT and MUSYA_SLCT use DS:SI, not the host's literal list.
        // The PC-98 binder already wrote the last literal to USERSTRING.
        auto packed = readPc98SelectorPacked(runtime_.guestMemory(),
            static_cast<std::uint16_t>(state.si), mapMode);
        if (mapMode) hostInput_.setMouseArea(512, 0, 639, 399);
        StartupAudioMenu startupMenu;
        if (textMode && !mapMode && hasSourceCall("WIDONGEN")) {
            startupMenu = startupAudioMenu(packed, sourceAudioCapabilities_);
            packed = startupMenu.packed;
        }
        const auto options = parsePc98SelectorOptions(packed);
        const auto optionCountForInput = static_cast<int>(options.size());
        // WIDSLC returns FFFF before backup allocation when ATMMAX=0.
        if (options.empty() && !mapMode) {
            writeVariable(state, "ISLCT", -1);
            state.dx = -1; // existing host convention for unspecified CPU DX
            if (textMode) writeVariable(state, "FLAG_LEFT_BOTTON_DISABLE", 0);
            return;
        }
        // The original RPGOPEN returns without initializing the row table
        // on an empty string, while MAP_IN_SLCT still polls. Do not invent
        // a valid choice or emulate its stale/invalid table access.
        if (options.empty()) {
            hostInput_.setMouseArea(0, 0, 639, 399);
            throw Error("PC-98 RPG selector has no rows");
        }
        int longestOptionBytes = 0;
        for (const auto& option : options)
            longestOptionBytes = std::max(longestOptionBytes, static_cast<int>(option.size()));
        const int widthBytes = std::max(Pc98SelectorLayout::minimumOptionWidthBytes,
                                        longestOptionBytes) + 2;
        const int height = optionCountForInput * Pc98SelectorLayout::rowStepScanlines +
            Pc98SelectorLayout::windowBottomMarginScanlines + 16;
        // WIDLOCATE retries forever for an unfit original rectangle.
        // Keep the source table cap, but explicitly reject impossible geometry
        // rather than silently cropping rows or corrupting host memory.
        if (widthBytes > 80 || height > 400) {
            if (mapMode) hostInput_.setMouseArea(0, 0, 639, 399);
            if (textMode) writeVariable(state, "FLAG_LEFT_BOTTON_DISABLE", 0);
            throw Error("PC-98 selector rectangle exceeds source VRAM");
        }
        // MAP_IN_SLCT: BX is CH_PARAM03, not a selector result until return.
        // Phase 1 polls, phase 2 waits before VRAM98REDRAW, phase 3 waits
        // after its optional second draw. Keep choice/phase across VM yields.
        const auto animeMode = static_cast<std::uint16_t>(state.bx);
        const bool animatedMap = mapMode && animeMode != 2 && mushaRuntime_.active();
        auto mapPhase = animatedMap ? readVariable(state, "PM2_MUSHA_SELECT_PHASE") : 0;
        const bool closingMap = mapPhase >= 2;
        std::int32_t selected = closingMap ? readVariable(state, "PM2_MUSHA_SELECT_RESULT") : 0;
        bool supplied = closingMap;
        bool suppliedByOneShot = false;
        const bool demoMode = readVariable(state, "WIDSDEMO") == 55;
        if (!demoMode && !closingMap) {
            if (!dialogSelections_.empty()) {
                selected = dialogSelections_.front();
                dialogSelections_.pop_front();
                supplied = true;
            } else if (dialogSelection_) {
                selected = *dialogSelection_;
                supplied = true;
                suppliedByOneShot = true;
            }
        }
        const bool cancelDisabled = textMode ||
            readVariable(state, "FLAG_LEFT_BOTTON_DISABLE") != 0;
        if (supplied && !closingMap && (selected < -1 || selected >= optionCountForInput ||
                         (selected == -1 && cancelDisabled))) {
            if (suppliedByOneShot) dialogSelection_.reset();
            supplied = false;
            suppliedByOneShot = false;
            selected = 0;
        }

        // WIDSLCT WINDOW_OPEN saves the selector rectangle, draws
        // BASE_SLCT_FLM, and WINDOW_CLOSE restores the saved VRAM. Keep that
        // lifecycle around the existing host choice seam so a yielded
        // SLCT/SLCTX has the real selector frame on the source page.
        auto selectorActive = readVariable(state, "PM2_SLCT_FRAME_ACTIVE");
        const int savedBank = readVariable(state, "PM2_SLCT_FRAME_BANK_PLUS_ONE");
        const int selectorBackupBank = selectorActive != 0
            ? (savedBank - 1)
            : readVariable(state, "WIDSBANK");
        const auto closeSelectorFrame = [&] {
            const auto displayPage = mapMode ? video_.displayPage() :
                static_cast<HardwarePage>(std::clamp(
                    readVariable(state, "PM2_SLCT_FRAME_DISPLAY_PAGE"), 0, 1));
            const auto writePage = mapMode ? video_.writePage() :
                static_cast<HardwarePage>(std::clamp(
                    readVariable(state, "PM2_SLCT_FRAME_WRITE_PAGE"), 0, 1));
            const auto restore = [&](HardwarePage page) {
                video_.selectPages(displayPage, page);
                selectedPatternBank_ = selectorBackupBank;
                video_.legacyWritePage().selectedBank = selectorBackupBank;
                // BACKLOAD calls C1PATPUT(BACKPAT=0), including its missing-slot return.
                putLiveBackupSlot(state, selectorBackupBank, 0);
                selectedPatternBank_ = 0;
                video_.legacyWritePage().selectedBank = 0;
            };
            restore(writePage);
            // WIDSLC_RPGCLOSE WINDOW_CLOSE -> PC98CLOSE: same BACKLOAD
            // record on the opposite page, not a separate backup image.
            if (readVariable(state, "PM2_SLCT_FRAME_TWO_SIDE") != 0)
                restore(writePage == HardwarePage::Page0
                    ? HardwarePage::Page1 : HardwarePage::Page0);
            video_.selectPages(displayPage, writePage);
            selectedPatternBank_ = 0;
            video_.legacyWritePage().selectedBank = 0;
            writeVariable(state, "PM2_PTBK_BANK", 0);
            writeVariable(state, "PM2_SLCT_FRAME_ACTIVE", 0);
            writeVariable(state, "PM2_SLCT_TEXT_RASTERIZED", 0);
            writeVariable(state, "PM2_SLCT_FRAME_TWO_SIDE", 0);
            writeVariable(state, "PM2_SLCT_FOCUS_LIVE", 0);
            writeVariable(state, "PM2_SLCT_FOCUS", -1);
        };

        // WINDOW_MENUBAR moves the resident origin, closes the old window,
        // then opens it using the SAME BACK_NOW_BANK (not the consumed WIDSBANK).
        // A host motion sample requests this while the original SLCT is yielded.
        if (readVariable(state, "PM2_SLCT_RELOCATE") != 0) {
            writeVariable(state, "PM2_SLCT_RELOCATE", 0);
            if (selectorActive != 0 && !mapMode && !demoMode && !supplied) {
                closeSelectorFrame();
                selectorActive = 0;
                writeVariable(state, "WID1X", readVariable(state, "PM2_SLCT_MOVE_X"));
                writeVariable(state, "WID1Y", readVariable(state, "PM2_SLCT_MOVE_Y"));
            }
        }

        if (selectorActive == 0) {
            writeVariable(state, "PM2_SLCT_TEXT_RASTERIZED", 0);
            // WIDSLC and WIDSLC_RPGOPEN both consume the one-shot
            // WIDSBANK and restore BACKSAVE_BANK=0 before WINDOW_OPEN.
            writeVariable(state, "PLEAN_MODE", mapMode ? 1 : 0);
            writeVariable(state, "WIDSBANK", 0);
            writeVariable(state, "PM2_SLCT_FRAME_BANK_PLUS_ONE", selectorBackupBank + 1);
            const auto& variables = runtime_.numericVariables();
            const auto coordinate = [&](const char* resident, const char* legacy,
                                        int initial) {
                if (const auto it = variables.find(resident); it != variables.end())
                    return static_cast<int>(it->second);
                if (const auto it = variables.find(legacy); it != variables.end())
                    return static_cast<int>(it->second);
                return initial;
            };
            int x = mapMode ? 68 : coordinate("WID1X", "PM2_SLCPOS_X", kPc98InitialDialogSelector.x);
            int y = mapMode ? 220 : coordinate("WID1Y", "PM2_SLCPOS_Y", kPc98InitialDialogSelector.y);
            // WIDLOCATE/WID_MOVECHK: signed lower bound, then move
            // the entire backing rectangle inside the 80x400 plane.
            // Oversized rectangles remain unsupported, not wrapped into
            // unrelated memory as an invalid original WORD could be.
            x = std::clamp(static_cast<int>(static_cast<std::int16_t>(x)),
                           0, std::max(0, 80 - widthBytes));
            y = std::clamp(static_cast<int>(static_cast<std::int16_t>(y)),
                           0, std::max(0, 400 - height));
            if (mapMode) {
                // WIDSLC_RPGCLOSE restores the ordinary WID1X/Y.
                writeVariable(state, "PM2_MUSHA_SELECTOR_X", x);
                writeVariable(state, "PM2_MUSHA_SELECTOR_Y", y);
            } else {
                // WINDOW_ALOC sets WIDSIFLG=0; the temporary relocation
                // code is commented out. WINDOW_DEALOC leaves the
                // corrected ordinary origin resident for the next call.
                writeVariable(state, "WID1X", x);
                writeVariable(state, "WID1Y", y);
                writeVariable(state, "PM2_SLCPOS_X", x);
                writeVariable(state, "PM2_SLCPOS_Y", y);
            }
            const auto displayPage = video_.displayPage();
            const auto writePage = video_.writePage();
            // BACKSAVE first selects physical VRAM, then clears the requested bank.
            patternDrawTarget_ = false;
            writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
            writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
            selectedPatternBank_ = selectorBackupBank;
            video_.legacyWritePage().selectedBank = selectorBackupBank;
            // WIDSLCT::BACKSAVE calls C1PATCLR before C1PATGTA.
            // Never accumulate one backup per closed selector in PARTBUF.
            clearPattern(state);
            int record = -1;
            if (captureWindowBankRect(state, selectorBackupBank, x, y,
                                      widthBytes, height, record)) {
                Pc98VideoFrameAssets assets;
                if (pc98VisualCatalog_ != nullptr) {
                    for (std::size_t corner = 0; corner < 4U; ++corner)
                        assets.selectorCorners[corner] =
                            pc98VisualCatalog_->selectorFrameCorner(corner);
                }
                const auto drawSelectorPage = [&]() -> bool {
                    (void)Pc98VideoWid::drawSelectorFrame(
                        video_.legacyWritePage(),
                        Pc98TextWindowRect{x, y, widthBytes, height},
                        assets.selectorCorners);
                    if (pc98GlyphAtlas_ != nullptr) {
                        auto candidate = video_.legacyWritePage();
                        const Pc98ByteRect textClip{
                            Pc98ByteX{static_cast<std::uint32_t>(x +
                                Pc98SelectorLayout::textOffsetXBytes)},
                            static_cast<std::uint32_t>(y +
                                Pc98SelectorLayout::textOffsetYScanlines),
                            static_cast<std::uint32_t>(std::max(1,
                                widthBytes - 2)),
                            static_cast<std::uint32_t>(std::max(1,
                                height - Pc98SelectorLayout::textOffsetYScanlines))};
                        bool textRasterized = true;
                        for (std::size_t index = 0;
                             textRasterized && index < options.size(); ++index) {
                            const int rowY = y +
                                Pc98SelectorLayout::textOffsetYScanlines +
                                static_cast<int>(index) *
                                    Pc98SelectorLayout::rowStepScanlines;
                            const auto shadow = Pc98VideoWid::rasterizeVtxText(
                                candidate, pc98GlyphAtlas_.get(), options[index],
                                textClip, x + Pc98SelectorLayout::textOffsetXBytes,
                                rowY + 2, 0, 0,
                                Pc98SelectorLayout::rowStepScanlines,
                                1, false, true);
                            const auto label = shadow.success
                                ? Pc98VideoWid::rasterizeVtxText(
                                    candidate, pc98GlyphAtlas_.get(), options[index],
                                    textClip,
                                    x + Pc98SelectorLayout::textOffsetXBytes,
                                    rowY, 0, 15,
                                    Pc98SelectorLayout::rowStepScanlines,
                                    1, false, true)
                                : Pc98VtxRasterResult{};
                            textRasterized = shadow.success && label.success;
                        }
                        if (textRasterized) {
                            auto& page = video_.legacyWritePage();
                            page.indexedPixels.swap(candidate.indexedPixels);
                            page.alpha.swap(candidate.alpha);
                            return true;
                        }
                    }
                    return false;
                };
                bool textDrawn = drawSelectorPage();
                if (mapMode) {
                    // WIDSLC_RPGOPEN: PLEAN_MODE=1 and PC98OPEN
                    // replays the frame and words on the other page.
                    video_.selectPages(displayPage, writePage == HardwarePage::Page0
                        ? HardwarePage::Page1 : HardwarePage::Page0);
                    const bool otherTextDrawn = drawSelectorPage();
                    textDrawn = textDrawn && otherTextDrawn;
                    video_.selectPages(displayPage, writePage);
                }
                writeVariable(state, "PM2_SLCT_TEXT_RASTERIZED", textDrawn ? 1 : 0);
                writeVariable(state, "PM2_SLCT_FRAME_TWO_SIDE", mapMode ? 1 : 0);
                writeVariable(state, "PM2_SLCT_FRAME_RECORD", record);
                writeVariable(state, "PM2_SLCT_FRAME_DISPLAY_PAGE",
                              static_cast<int>(displayPage));
                writeVariable(state, "PM2_SLCT_FRAME_WRITE_PAGE",
                              static_cast<int>(writePage));
                writeVariable(state, "PM2_SLCT_FRAME_ACTIVE", 1);
                // Direct native-only consumers retain presentation fallback until
                // RetailSession claims live focus.
                writeVariable(state, "PM2_SLCT_FOCUS_LIVE", 0);
                writeVariable(state, "PM2_SLCT_FOCUS", -1);
                // WIDMNUINI sets the flag; WIDFREAM ON/OFF are RET-only.
                writeVariable(state, "WIDMNUBER_FLAG", 1);
            }
            // BACKSAVE ends in NORMAL_BANK, not the caller's former bank.
            selectedPatternBank_ = 0;
            video_.legacyWritePage().selectedBank = 0;
            writeVariable(state, "PM2_PTBK_BANK", 0);
        }

        // VIEWMAP 520-590: the logical VRAM98FLAG is NOT the current
        // physical write page after SHOW2WRT/REV. Keep the flag separately.
        const auto pageFor = [](int flag) {
            return flag == 0 ? HardwarePage::Page0 : HardwarePage::Page1;
        };
        const auto selectPageFlag = [&](int flag) {
            writeVariable(state, "PM2_MUSHA_SELECT_VRAM_FLAG", flag);
            video_.selectPages(pageFor(1 - flag), pageFor(flag));
        };
        const auto showAndPoll = [&] {
            if (animeMode != 0) mushaRuntime_.repeat_selector_girl_animation();
            const auto flag = readVariable(state, "PM2_MUSHA_SELECT_VRAM_FLAG");
            // Source SHOW2WRT selects the opposite page for both operations.
            const auto page = pageFor(1 - flag);
            video_.selectPages(page, page);
        };
        const auto setMapWait = [&](int ticks) {
            writeVariable(state, "PM2_MUSHA_SELECT_WAIT", ticks);
            writeVariable(state, "PM2_MUSHA_SELECT_WAIT_ACTIVE", ticks > 0 ? 1 : 0);
        };
        const auto suspendMapClose = [&] {
            state.yield = true;
            state.repeatOnYield = true;
            state.yieldReason = "WWMUSYA map selection closing";
        };
        if (animatedMap && mapPhase == 0) {
            mushaRuntime_.begin_scripted_shift(); // VRAM98START clears direction accumulation
            writeVariable(state, "PM2_MUSHA_SELECT_VRAM_FLAG", 0);
            video_.selectPages(HardwarePage::Page0, HardwarePage::Page0);
            drawMusha(state, true);
            setMapWait(0); // TIMER_SET(0) before the first RPGREAD
            mapPhase = 1;
            writeVariable(state, "PM2_MUSHA_SELECT_PHASE", mapPhase);
            showAndPoll();
        }

        // WIDSLC opens and backs up the window before TMVWAT. Keep it
        // visible throughout the demo wait, including native re-entry.
        if (demoMode && !closingMap) {
            // Retail WIDSLCT.ASM::WIDSLC_START_DEMO and WIDSLC_RPGREAD_DEMO
            // call TMVWAT(WIDSDEMOWAIT) BEFORE RANDAM.  Do not consume a
            // random sample while the original demo selection is waiting.
            const auto demoWaitTicks = std::max<std::int32_t>(
                0, readVariable(state, "WIDSDEMOWAIT"));
            const auto nativeName = mapMode ? "WWMUSYA" : textMode ? "SLCTX" : "SLCT";
            if (interactive_ && demoWaitTicks > 0) {
                if (hostWaitResumeNative_ == nativeName) {
                    if (readVariable(state, "PM2_VSYNC_MAIN_REMAINING") > 0) {
                        state.yield = true;
                        state.yieldReason = "SLCT demo V-SYNC wait";
                        state.repeatOnYield = true;
                        return;
                    }
                    hostWaitResumeNative_.clear();
                } else {
                    writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", demoWaitTicks);
                    writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 1);
                    state.yield = true;
                    state.yieldReason = "SLCT demo V-SYNC wait";
                    state.repeatOnYield = true;
                    return;
                }
            }
            writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", 0);
            writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 0);
            writeVariable(state, "PM2_SLCT_DEMO_WAIT_COUNT",
                          readVariable(state, "PM2_SLCT_DEMO_WAIT_COUNT") + 1);
            writeVariable(state, "PM2_SLCT_DEMO_WAIT_TICKS",
                          readVariable(state, "PM2_SLCT_DEMO_WAIT_TICKS") +
                              demoWaitTicks);
        }
        if (demoMode && !closingMap) {
            const auto optionCount = optionCountForInput;
            if (optionCount > 0) {
                // WIDSLCT adds one RANDAM slot for the source's "no
                // selection" result when the right button is enabled, then
                // maps that final slot back to WIDSNM=FFFFH.
                const bool rightButtonEnabled =
                    !textMode && readVariable(state, "FLAG_LEFT_BOTTON_DISABLE") == 0;
                const auto maximum = std::min<std::int32_t>(
                    optionCount + (rightButtonEnabled ? 1 : 0), 200);
                const auto random = sourceRandam(state, static_cast<std::uint16_t>(maximum));
                selected = random - 1;
                if (selected >= optionCount) selected = -1;
                supplied = true;
            }
        }

        // Noninteractive input has a uniform first-choice default. A test
        // that needs a particular route must provide a selection explicitly;
        // a four-option list is not necessarily a schedule menu.
        // CHILD.ASM MAIN_F_RPG_SLC_READ returns WIDSNM in BX. The
        // child VIEWMAP.MAP_IN_SLCT loops internally on -2; never publish
        // it as a completed WWMUSYA(15) PM-BASIC call.
        if (mapMode) writeVariable(state, "PM2_RPGREAD_RESULT",
            (supplied || !interactive_) ? selected : -2);
        if (animatedMap) {
            if (mapPhase == 1 && !supplied && interactive_) {
                if (readVariable(state, "PM2_MUSHA_SELECT_WAIT") == 0) {
                    setMapWait(7); // TIME_MAP_MOVE, child VSYNC8
                    const auto flag = readVariable(state, "PM2_MUSHA_SELECT_VRAM_FLAG");
                    selectPageFlag(flag);     // VRAM98REV: XOR twice
                    selectPageFlag(1 - flag); // VRAM98CHG
                    drawMusha(state, false);
                    showAndPoll();
                }
            } else {
                if (mapPhase == 1) {
                    writeVariable(state, "PM2_MUSHA_SELECT_RESULT", selected);
                    if (suppliedByOneShot) dialogSelection_.reset();
                    mapPhase = 2;
                    writeVariable(state, "PM2_MUSHA_SELECT_PHASE", mapPhase);
                }
                if (interactive_ && readVariable(state, "PM2_MUSHA_SELECT_WAIT") > 0) {
                    suspendMapClose();
                    return;
                }
                if (mapPhase == 2) {
                    // VRAM98REDRAW first waits for the previous interval,
                    // then redraws once (twice if the first bank is 1).
                    const auto flag = 1 - readVariable(state, "PM2_MUSHA_SELECT_VRAM_FLAG");
                    selectPageFlag(flag);
                    drawMusha(state, false);
                    if (flag == 1) {
                        selectPageFlag(0);
                        drawMusha(state, false);
                        if (interactive_) {
                            writeVariable(state, "PM2_MUSHA_SELECT_PHASE", 3);
                            setMapWait(7);
                            suspendMapClose();
                            return;
                        }
                    }
                }
                video_.selectPages(HardwarePage::Page0, HardwarePage::Page0);
                writeVariable(state, "PM2_MUSHA_SELECT_VRAM_FLAG", 0);
                writeVariable(state, "PM2_MUSHA_SELECT_PHASE", 0);
                writeVariable(state, "PM2_MUSHA_SELECT_RESULT", 0);
                setMapWait(0);
                if (hostWaitResumeNative_ == "WWMUSYA") hostWaitResumeNative_.clear();
            }
        }
        if ((supplied || !interactive_) &&
            readVariable(state, "PM2_SLCT_FRAME_ACTIVE") != 0)
            closeSelectorFrame();
        if (supplied || !interactive_) {
            if (mapMode) {
                // RPG_SLCT_OUT restores the mouse area, then MUSYA_SLCT
                // POP BX returns the selection. It never assigns ISLCT.
                hostInput_.setMouseArea(0, 0, 639, 399);
                const auto& mouse = hostInput_.mouseState();
                state.ax = mouse.x;
                state.bx = selected;
                state.cx = 639;
                state.dx = ((mouse.leftDown() ? 0 : 1) << 8) |
                           (mouse.rightDown() ? 0 : 1);
            } else {
                if (!startupMenu.sourceIndices.empty() && selected >= 0 &&
                    static_cast<std::size_t>(selected) < startupMenu.sourceIndices.size())
                    selected = startupMenu.sourceIndices[static_cast<std::size_t>(selected)];
                state.dx = selected;
                writeVariable(state, "ISLCT", selected);
                if (textMode) writeVariable(state, "FLAG_LEFT_BOTTON_DISABLE", 0);
            }
        }
        if (suppliedByOneShot) {
            dialogSelection_.reset();
        } else if (!supplied && interactive_) {
            state.yield = true;
            state.yieldReason = mapMode ? "WWMUSYA map selection"
                : textMode ? "SLCTX dialog selection" : "SLCT dialog selection";
            state.repeatOnYield = true;
        }
    };
    nativeApi_.registerFunction("SLCT", [select](PmBasicAbiState& state) {
        select(state, false);
    });
    nativeApi_.registerFunction("SLCTX", [select](PmBasicAbiState& state) {
        select(state, true);
    });

    // WIDMUSYA remains the retail PM-BASIC ABI, but MushaRuntime now owns
    // canonical field-session state. PM2_MAP_* values below are one-way
    // compatibility projections only; no Musha operation reads them back.
    const auto projectMushaState = [this](PmBasicAbiState& state) {
        if (!mushaRuntime_.active()) {
            // These variables are only a one-way compatibility projection,
            // so do not leave stale field values after the runtime is inactive.
            static constexpr const char* kProjected[] = {
                "PM2_MAP_TYPE", "PM2_MAP_LOC_X", "PM2_MAP_LOC_Y",
                "PM2_GIRL_LOC_X", "PM2_GIRL_LOC_Y", "PM2_MAP_BANK",
                "PM2_MAP_MODE", "PM2_GIRL_DIR", "PM2_MAP_GRAND",
                "PM2_MAP_ORIGINAL_X", "PM2_MAP_ORIGINAL_Y",
                "PM2_MAP_SHIFT_MODE", "PM2_MAP_FALL_LENGTH", "PM2_MAP_CAMP",
                "PM2_MAP_CAMP_ACTIVE", "PM2_MAP_CAMP_BANK",
                "PM2_MAP_CAMP_SAVED_DIR",
                "PM2_MAP_DAYLIGHT", "PM2_MAP_GUARDIAN_STAR",
                "PM2_MAP_DAY_TIMER", "PM2_MAP_NIGHT_TIMER", "PM2_MAP_TIMER",
            };
            for (const auto* name : kProjected) writeVariable(state, name, 0);
            return;
        }
        const auto& field = mushaRuntime_.state();
        const auto abi = mushaRuntime_.abi_snapshot();
        writeVariable(state, "PM2_MAP_TYPE", static_cast<std::int32_t>(field.map));
        writeVariable(state, "PM2_MAP_LOC_X", field.map_x);
        writeVariable(state, "PM2_MAP_LOC_Y", field.map_y);
        writeVariable(state, "PM2_GIRL_LOC_X", field.girl_x);
        writeVariable(state, "PM2_GIRL_LOC_Y", field.girl_y);
        writeVariable(state, "PM2_MAP_BANK", field.chip_bank_mask);
        writeVariable(state, "PM2_MAP_MODE", field.rpg_mode ? 2 : 1);
        writeVariable(state, "PM2_GIRL_DIR", abi.pdir);
        writeVariable(state, "PM2_MAP_GRAND", abi.pgrand);
        writeVariable(state, "PM2_MAP_ORIGINAL_X", abi.musx);
        writeVariable(state, "PM2_MAP_ORIGINAL_Y", abi.musy);
        writeVariable(state, "PM2_MAP_SHIFT_MODE", field.shift_mode);
        writeVariable(state, "PM2_MAP_FALL_LENGTH", field.fall_effect_length);
        writeVariable(state, "PM2_MAP_CAMP", field.camp_state);
        writeVariable(state, "PM2_MAP_CAMP_ACTIVE",
                      field.camp_active ? 1 : 0);
        writeVariable(state, "PM2_MAP_CAMP_BANK",
                      field.camp_active ? 5 : 0);
        writeVariable(state, "PM2_MAP_CAMP_SAVED_DIR",
                      field.camp_active
                          ? static_cast<std::int32_t>(field.camp_saved_direction)
                          : 0);
        writeVariable(state, "PM2_MAP_DAYLIGHT", field.daylight);
        writeVariable(state, "PM2_MAP_GUARDIAN_STAR", field.guardian_star);
        writeVariable(state, "PM2_MAP_DAY_TIMER", field.day_budget);
        writeVariable(state, "PM2_MAP_NIGHT_TIMER", field.night_budget);
        writeVariable(state, "PM2_MAP_TIMER", field.remaining_time);
    };
    nativeApi_.registerFunction("WWMUSYA", [this, projectMushaState, select, drawMusha](PmBasicAbiState& state) {
        const auto function = static_cast<std::uint16_t>(state.ax);
        // WIDMUSYA rejects out-of-range selectors before touching the field.
        if (function < 1 || function > 24) {
            wwMushaAdapter_.dispatch(state);
            return;
        }
        const auto redrawMode = function == 5 ? static_cast<std::uint16_t>(state.di)
                                              : static_cast<std::uint16_t>(state.bx);
        if (function == 18) {
            const auto phase = static_cast<std::uint8_t>(state.bx);
            if (phase < 1 || phase > 4) {
                state.ax = 17;
                state.bp = 34;
                return;
            }
        }

        // VIEWMAP:602-631 / 4667-4796. MAP_SHIFT is a blocking child
        // operation, not a single jump to its terminal coordinates. Keep
        // progress in checkpointed VM variables and the two hardware pages.
        if (function == 13) {
            // MUSYA_MAPSHIFT writes the five parent DATA words even when
            // the child returns immediately for a zero shift count.
            if (!state.retryingPendingCall) {
                constexpr std::array<const char*, 5> names{
                    "CH_PARAM01", "CH_PARAM02", "CH_PARAM03", "CH_PARAM04", "CH_PARAM05"};
                const std::array<int, 5> words{state.bx, state.cx, state.dx, state.si, state.di};
                for (std::size_t i = 0; i < names.size(); ++i)
                    writeVariable(state, names[i], static_cast<std::int16_t>(words[i]));
            }
            const auto count = static_cast<std::uint16_t>(state.di);
            if (count == 0) { state.ax = 0; return; } // before VRAM98START
            const MushaShift delta{static_cast<std::int16_t>(state.bx),
                                   static_cast<std::int16_t>(state.cx),
                                   static_cast<std::int16_t>(state.dx),
                                   static_cast<std::int16_t>(state.si), 1};
            auto remaining = readVariable(state, "PM2_MUSHA_SHIFT_LEFT");
            auto stage = readVariable(state, "PM2_MUSHA_SHIFT_STAGE");
            const auto draw = [&] { drawMusha(state, false); };
            const auto changePage = [&] {
                const auto previous = video_.writePage();
                video_.selectPages(previous, previous == HardwarePage::Page0
                    ? HardwarePage::Page1 : HardwarePage::Page0);
            };
            const auto wait = [&] {
                writeVariable(state, "PM2_MUSHA_SHIFT_WAIT", 7);
                writeVariable(state, "PM2_MUSHA_SHIFT_WAIT_ACTIVE", 1);
                state.yield = true;
                state.repeatOnYield = true;
                state.yieldReason = "WWMUSYA map shift";
            };
            const auto finish = [&] {
                video_.selectPages(HardwarePage::Page0, HardwarePage::Page0);
                mushaRuntime_.finish_scripted_shift(count);
                projectMushaState(state);
                writeVariable(state, "PM2_MUSHA_SHIFT_STAGE", 0);
                writeVariable(state, "PM2_MUSHA_SHIFT_LEFT", 0);
                writeVariable(state, "PM2_MUSHA_SHIFT_WAIT", 0);
                writeVariable(state, "PM2_MUSHA_SHIFT_WAIT_ACTIVE", 0);
                if (hostWaitResumeNative_ == "WWMUSYA") hostWaitResumeNative_.clear();
                pendingMushaDirectionInput_.reset();
                wwMushaAdapter_.clear_pending_input();
                state.ax = 0;
            };
            if (stage == 0) {
                if (!mushaRuntime_.active()) throw Error("MAP_SHIFT without field");
                mushaRuntime_.begin_scripted_shift();
                pendingMushaDirectionInput_.reset();
                wwMushaAdapter_.clear_pending_input();
                video_.selectPages(HardwarePage::Page0, HardwarePage::Page0);
                drawMusha(state, true); // VRAM98START preserves ANIME_CNT
                remaining = count;
                stage = 1;
                writeVariable(state, "PM2_MUSHA_SHIFT_STAGE", stage);
                writeVariable(state, "PM2_MUSHA_SHIFT_LEFT", remaining);
            } else if (interactive_ && readVariable(state, "PM2_MUSHA_SHIFT_WAIT") > 0) {
                // A repeated instruction or input acknowledgment cannot
                // consume the original child timer before seven source ticks.
                state.yield = true;
                state.repeatOnYield = true;
                state.yieldReason = "WWMUSYA map shift";
                return;
            }
            if (stage == 2) { finish(); return; }
            while (remaining > 0) {
                mushaRuntime_.shift(delta);
                changePage();
                draw();
                projectMushaState(state);
                writeVariable(state, "PM2_MUSHA_SHIFT_LEFT", --remaining);
                if (interactive_) { wait(); return; }
            }
            // VRAM98REDRAW toggles once, and if that selects bank 1 it
            // toggles again and waits seven ticks before VRAM98STOP.
            changePage();
            draw();
            if (video_.writePage() == HardwarePage::Page1) {
                changePage();
                draw();
                if (interactive_) {
                    writeVariable(state, "PM2_MUSHA_SHIFT_STAGE", 2);
                    wait();
                    return;
                }
            }
            finish();
            return;
        }

        // VIEWMAP:878-927 MAP_CAMP changes bank 5 and GIRL_DIR first,
        // then VRAM98START followed by exactly two timed VRAM98CHG draws.
        // Do not reload the camp bank or resave GIRL_DIR on native re-entry.
        if (function == 14) {
            auto remaining = readVariable(state, "PM2_MUSHA_CAMP_DRAWS_LEFT");
            const bool inProgress = readVariable(state, "PM2_MUSHA_CAMP_DRAW_ACTIVE") != 0;
            const auto suspend = [&] {
                state.yield = true;
                state.repeatOnYield = true;
                state.yieldReason = "WWMUSYA camp redraw";
            };
            if (!inProgress) {
                // Keep the incoming native AX intact until the child returns.
                auto camp = state;
                wwMushaAdapter_.dispatch(camp);
                projectMushaState(state);
                mushaRuntime_.begin_scripted_shift();
                video_.selectPages(HardwarePage::Page0, HardwarePage::Page0);
                drawMusha(state, true); // VRAM98START preserves ANIME_CNT
                remaining = 2;
                writeVariable(state, "PM2_MUSHA_CAMP_DRAW_ACTIVE", 1);
                writeVariable(state, "PM2_MUSHA_CAMP_DRAWS_LEFT", remaining);
            } else if (interactive_ && readVariable(state, "PM2_MUSHA_CAMP_WAIT") > 0) {
                suspend();
                return;
            }
            while (remaining > 0) {
                const auto previous = video_.writePage();
                video_.selectPages(previous, previous == HardwarePage::Page0
                    ? HardwarePage::Page1 : HardwarePage::Page0);
                drawMusha(state, false);
                writeVariable(state, "PM2_MUSHA_CAMP_DRAWS_LEFT", --remaining);
                if (interactive_) {
                    writeVariable(state, "PM2_MUSHA_CAMP_WAIT", 7);
                    writeVariable(state, "PM2_MUSHA_CAMP_WAIT_ACTIVE", 1);
                    suspend();
                    return;
                }
            }
            video_.selectPages(HardwarePage::Page0, HardwarePage::Page0);
            writeVariable(state, "PM2_MUSHA_CAMP_DRAW_ACTIVE", 0);
            writeVariable(state, "PM2_MUSHA_CAMP_WAIT", 0);
            writeVariable(state, "PM2_MUSHA_CAMP_WAIT_ACTIVE", 0);
            state.ax = 0;
            return;
        }

        // VIEWMAP MAP_RPG_MODE/NORMAL_MODE -> CHILD calls 14/15.
        // Release gates must finish before the child-mode ABI is committed.
        if (function == 6 && mushaRuntime_.active()) {
            if (!openMushaDirectionPanel(state)) return;
            pendingMushaDirectionInput_.reset();
            wwMushaAdapter_.clear_pending_input();
        }
        if (function == 7) {
            if (!closeMushaDirectionPanel(state)) return;
            pendingMushaDirectionInput_.reset();
            wwMushaAdapter_.clear_pending_input();
        }
        if (function == 15) {
            // Use the same selector input and backup lifecycle, but retain
            // the separate RPG window placement and BX return contract.
            if (!state.retryingPendingCall) {
                writeVariable(state, "CH_PARAM01", kPc98VirtualDataSelector);
                writeVariable(state, "CH_PARAM02", static_cast<std::int16_t>(state.si));
                writeVariable(state, "CH_PARAM03", static_cast<std::int16_t>(state.bx));
            }
            select(state, false, true);
            return;
        }

        if (function == 3) {
            const auto phase = static_cast<std::uint8_t>(state.bx);
            if (static_cast<std::int16_t>(state.bx) <= 4)
                writeVariable(state, "FLAG_DAYLIGHT", state.bx);
            if (phase == 6 || phase == 7 || phase < 1 || phase > 7) {
                // WIDMUSYA:248-268,301-307: no CHILD_PROCESS_JUMP,
                // no walk/timer results. WIDMUSYA dispatch left AX=2, BP=4.
                state.ax = 2;
                state.bp = 4;
                if (mushaRuntime_.active() && mushaRuntime_.state().map == MushaMapId::W0) {
                    if (phase == 6) applyP10Off(state);
                    if (phase == 7) { applyP10On(state); state.ax = 1; }
                }
                return;
            }
        }

        // MUSYAE.COM calls WIDDIRSL_RD during selector 3's field wait.
        // Sample input and mirror its image selection; the adapter remains
        // the sole owner of movement and time debits.
        const bool widdDemoField = function == 3 &&
            readVariable(state, "WIDDDEMO") == 55 &&
            mushaRuntime_.active() && mushaRuntime_.state().rpg_mode;
        if (widdDemoField) {
            // WIDDIRSL_RD_DEMO waits two timer ticks, advances its 1..5
            // direction machine, then returns signed CX/DX deltas. Feed
            // those source deltas into MushaRuntime's existing movement
            // accumulator; MAP_MOVE also sums reads and applies each axis's
            // sign at its movement timer boundary.
            const auto& variables = runtime_.numericVariables();
            if (!variables.contains("WIDDDEMO_NOW"))
                writeVariable(state, "WIDDDEMO_NOW", 1);
            if (!variables.contains("WIDDDEMO_NOW2"))
                writeVariable(state, "WIDDDEMO_NOW2", 1);
            if (runtime_.variable("PM2_WIDDDEMO_WAIT_ACTIVE") == 0) {
                writeVariable(state, "PM2_WIDDDEMO_WAIT_REMAINING", 2);
                writeVariable(state, "PM2_WIDDDEMO_WAIT_ACTIVE", 1);
            }

            pendingMushaDirectionInput_.reset();
            wwMushaAdapter_.clear_pending_input(); // demo ignores physical keys
            std::int64_t summedX = 0;
            std::int64_t summedY = 0;
            std::size_t reads = 0;
            bool camp = false;
            const auto readDirection = [&] {
                auto direction = runtime_.variable("WIDDDEMO_NOW");
                if (direction == 5) {
                    direction = sourceRandam(state, 4);
                    writeVariable(state, "WIDDDEMO_NOW", direction);
                }

                auto count = runtime_.variable("WIDDDEMO_NOW2") + 1;
                if (count >= 200) {
                    count = 0;
                    if (sourceRandam(state, 10) == 2) {
                        direction = 5;
                    } else if (direction == 1) {
                        direction = 3;
                    } else if (direction == 2) {
                        direction = 4;
                    } else if (direction == 3) {
                        direction = 2;
                    } else {
                        direction = 1;
                    }
                    writeVariable(state, "WIDDDEMO_NOW", direction);
                }
                writeVariable(state, "WIDDDEMO_NOW2", count);
                ++reads;

                // The demo's direction 3 returns CX=+1 and 4 returns CX=-1,
                // opposite the normal WIDMAIN left/right deltas. Preserve
                // the returned coordinates through the host action mapping.
                if (direction == 5) camp = true;
                else if (direction == 1) --summedY;
                else if (direction == 2) ++summedY;
                else if (direction == 3) ++summedX;
                else if (direction == 4) --summedX;
            };

            if (!interactive_ || !hostTick60_) {
                // Headless runs have no V-SYNC clock. One resumed field call
                // stands for one completed TMVWAT(2) read.
                readDirection();
                writeVariable(state, "PM2_WIDDDEMO_WAIT_REMAINING", 2);
            } else {
                auto remaining = std::max(
                    0, runtime_.variable("PM2_WIDDDEMO_WAIT_REMAINING"));

                // A read already inside MAP_MOVE_MOUSE is not preempted by
                // TIME_OUT_CHECK, nor is the opposite VRAM phase.
                if (mushaRuntime_.state().remaining_time > 0 ||
                    mushaRuntime_.waitingForMovementInput() ||
                    mushaRuntime_.state().walk_vram_flag) {
                    while (remaining <= 0 && reads < 512U && !camp) {
                        readDirection();
                        remaining += 2;
                    }
                }
                // If the host clock jumped by an unusually large amount,
                // coalesce overdue reads into the same source axis sum.
                if (remaining <= 0) remaining = 2;
                writeVariable(state, "PM2_WIDDDEMO_WAIT_REMAINING", remaining);
            }
            if (camp || summedX != 0 || summedY != 0) {
                MushaInputFrame generated;
                generated.back = camp;
                generated.right = summedX > 0;
                generated.left = summedX < 0;
                generated.down = summedY > 0;
                generated.up = summedY < 0;
                wwMushaAdapter_.submit_input(generated);
            }
        }
        if (function == 3 && !widdDemoField)
            writeVariable(state, "PM2_WIDDDEMO_WAIT_ACTIVE", 0);
        if (!widdDemoField && function == 3 &&
            mushaRuntime_.active() && mushaRuntime_.state().rpg_mode &&
            readVariable(state, "FLAG_DIRSL_OPEN") != 0) {
            // WIDDIRSL WIDMAIN: key input stops the cursor; mouse motion
            // or either effective button starts it. MSCMV2 uses raw buttons,
            // while MSCSRT consumes a delayed read, including after repaint.
            auto input = pendingMushaDirectionInput_.value_or(MushaInputFrame{});
            if (interactive_) {
                constexpr auto cursorFlag = "PM2_SOURCE_MOUSE_CURSOR_ACTIVE";
                const auto keys = hostInput_.directionPanelKeys();
                const auto previous = readVariable(state, "PM2_MUSHA_DIRECTION_SELECTION");
                bool cursor = readVariable(state, cursorFlag) != 0;
                const auto startCursor = [&] {
                    (void)hostInput_.readDelayedMouseButtons();
                    cursor = true;
                };
                if (keys.camp || keys.dx != 0 || keys.dy != 0) {
                    input = {};
                    input.back = keys.camp;
                    input.left = keys.dx < 0; input.right = keys.dx > 0;
                    input.up = keys.dy < 0; input.down = keys.dy > 0;
                    input.source_dx = keys.dx; input.source_dy = keys.dy;
                    if (cursor) {
                        cursor = false;
                        hostInput_.clearMouseDirection();
                    }
                } else if (!pendingMushaDirectionInput_) {
                    const auto& mouse = hostInput_.mouseState();
                    const bool pressed = mouse.leftDown() || mouse.rightDown();
                    if (!cursor && (pressed || mouse.directionX != 0 || mouse.directionY != 0))
                        startCursor();
                    if (cursor && pressed) {
                        switch (Pc98MushaDirectionLayout::hitTestSourceCursor(mouse.x, mouse.y)) {
                        case 1: input.up = true; break;
                        case 2: input.down = true; break;
                        case 3: input.left = true; break;
                        case 4: input.right = true; break;
                        case 5: input.back = true; break;
                        default: break;
                        }
                    }
                    const auto selected = mushaDirectionSelectionForInput(input);
                    if (cursor && selected != previous) {
                        cursor = false;
                        if (selected != 5) startCursor();
                    }
                } else if (cursor) {
                    // Semantic controller/touch fallback is not a PC-98 IRQ.
                    cursor = false;
                    hostInput_.clearMouseDirection();
                }
                writeVariable(state, cursorFlag, cursor ? 1 : 0);
            }
            if (interactive_ || pendingMushaDirectionInput_) {
                const int selected = mushaDirectionSelectionForInput(input);
                if (selected != readVariable(state, "PM2_MUSHA_DIRECTION_SELECTION"))
                    (void)paintMushaDirectionPanel(state, selected, false);
                writeVariable(state, "PM2_MUSHA_DIRECTION_SELECTION", selected);
                wwMushaAdapter_.submit_input(input);
            }
        }
        if (function == 3) pendingMushaDirectionInput_.reset();
        const auto phase = static_cast<std::uint8_t>(state.bx);
        // WIDMUSYA.ASM MUSYA_WALK (3) chooses PALET_DAYLIGHT/NIGHT before
        // CHILD_PROCESS_TIMER, and MUSYA_DAY_NIGHT (18) does so in place.
        // The adapter may yield while that child timer waits for field input;
        // applying NORMIN afterward would leave the staged palette visible
        // only through the host fallback until a later completed walk.
        const bool firstWalkCall = function != 3 ||
            runtime_.variable("PM2_PC98_MUSHA_PALETTE_WALK_PENDING") == 0;
        if ((function == 3 || function == 18) && firstWalkCall &&
            phase >= 1 && phase <= 4 && mushaRuntime_.active()) {
            constexpr std::array<int, 6> kDay{1, 2, 3, 4, 4, 4};
            constexpr std::array<int, 6> kNight{5, 6, 7, 8, 8, 4};
            const int region = static_cast<int>(mushaRuntime_.state().map);
            if (region >= 1 && region <= 6) {
                const auto index = static_cast<std::size_t>(region - 1);
                if (phase == 3 || phase == 4) {
                    startMushaPaletteTransition(state,
                        phase == 3 ? kDay[index] : kNight[index],
                        phase == 3 ? kNight[index] : kDay[index]);
                } else {
                    applyMushaPalette(state, phase == 1 ? kDay[index] : kNight[index]);
                }
            }
        }
        if (function == 3)
            runtime_.setVariable("PM2_PC98_MUSHA_PALETTE_WALK_PENDING", 1);
        if (function == 3) {
            // PARASET copies sensitivity into CH_PARAM01 once before the
            // blocking child walk. Resume must not re-read parent DATA.
            if (firstWalkCall)
                writeVariable(state, "CH_PARAM01", readVariable(state, "B_KANJUSEI"));
            wwMushaAdapter_.set_walk_event_context(
                readVariable(state, "CH_PARAM01"), [this, &state] {
                    // MUSYAE's XRANDAM(100) uses the same 1..100 conversion
                    // as RANDAM.ASM and consumes one sample from checkpointed
                    // PC-98 random state. This callback is invoked only when
                    // the 80-step threshold is reached and sensitivity >=150.
                    return sourceRandam(state, 100);
                });
        } else {
            wwMushaAdapter_.set_walk_event_context(0, {});
        }
        const auto beforeMushaViewport = mushaRuntime_.state();
        const bool westMapWalk = function == 3 && mushaRuntime_.active() &&
            mushaRuntime_.state().map == MushaMapId::W0;
        // WIDMUSYA:270-282 attaches the west-map palette interrupt
        // before entering the blocking child walk, not after it returns.
        if (westMapWalk && firstWalkCall && (phase == 1 || phase == 2))
            applyP10On(state);
        const bool startsWalk = function == 3 && phase >= 1 && phase <= 5 &&
            mushaRuntime_.active() && !mushaRuntime_.walking();
        if (startsWalk) {
            video_.selectPages(HardwarePage::Page0, HardwarePage::Page0);
            drawMusha(state, true); // VRAM98START preserves ANIME_CNT.
        }
        wwMushaAdapter_.dispatch(state);
        if (function == 22) applyP10Off(state);
        wwMushaAdapter_.set_walk_event_context(0, {});
        if (function == 3 && !state.yield) {
            runtime_.setVariable("PM2_WIDDDEMO_WAIT_ACTIVE", 0);
            runtime_.setVariable("PM2_PC98_MUSHA_PALETTE_WALK_PENDING", 0);
        }
        projectMushaState(state);
        // CHILD.ASM MAIN_F_RPG_DIR_OPEN is performed by MUSYAE.COM,
        // not by PM-BASIC.  Bridge that child-owned source producer at the
        // transition into RPG field mode, not in the host renderer.
        if (!state.yield && function == 16) {
            // PT_YAJI_LD selects real VRAM and clears/reloads bank 13.
            // A resource cache hit is not equivalent to this explicit load.
            patternDrawTarget_ = 0;
            writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
            selectedPatternBank_ = 13;
            video_.legacyWritePage().selectedBank = 13;
            writeVariable(state, "PM2_PTBK_BANK", 13);
            clearPattern(state);
            (void)ensureMushaDirectionBank(state);
            // WIDDIRSL_PTLOAD only loads patterns; no OPEN or repaint.
        }
        const auto& afterMushaViewport = mushaRuntime_.state();
        const bool mushaViewportChanged =
            beforeMushaViewport.active != afterMushaViewport.active ||
            beforeMushaViewport.map != afterMushaViewport.map ||
            beforeMushaViewport.resources.get() !=
                afterMushaViewport.resources.get() ||
            beforeMushaViewport.map_x != afterMushaViewport.map_x ||
            beforeMushaViewport.map_y != afterMushaViewport.map_y ||
            beforeMushaViewport.girl_x != afterMushaViewport.girl_x ||
            beforeMushaViewport.girl_y != afterMushaViewport.girl_y ||
            beforeMushaViewport.direction != afterMushaViewport.direction ||
            beforeMushaViewport.girl_animation_phase !=
                afterMushaViewport.girl_animation_phase ||
            beforeMushaViewport.pgrand != afterMushaViewport.pgrand ||
            beforeMushaViewport.girl_visible != afterMushaViewport.girl_visible ||
            beforeMushaViewport.rpg_mode != afterMushaViewport.rpg_mode ||
            beforeMushaViewport.daylight != afterMushaViewport.daylight ||
            beforeMushaViewport.map_mutation_flags !=
                afterMushaViewport.map_mutation_flags ||
            beforeMushaViewport.treasure_state !=
                afterMushaViewport.treasure_state ||
            beforeMushaViewport.guardian_star != afterMushaViewport.guardian_star ||
            beforeMushaViewport.active_effect != afterMushaViewport.active_effect ||
            beforeMushaViewport.effect_step != afterMushaViewport.effect_step;
        // MUSYAE FUNCTION_ENTRY only draws for LOAD/REDRAW, MAP_MOVE,
        // MAP_EFC_SET, MAP_SHIFT and MAP_CAMP. Resource reload, direction
        // setters, mode changes and timer/status queries must not paint.
        // In particular MAPSET retains the old coordinates until RELOC.
        const bool drawsViewport = function == 1 || function == 3 ||
            function == 4 || function == 5 || function == 8;
        // VIEWMAP::MAP_MOVE_2/3 calls VIEW_DRAW after every expired
        // movement timer, even when the input and the character stayed still.
        // The child toggles VRAM98FLAG once for each such walk/slip redraw.
        const bool walkRedrawDue = function == 3 &&
            beforeMushaViewport.walk_vram_flag != afterMushaViewport.walk_vram_flag;
        if (function == 3 && mushaRuntime_.active() && phase >= 1 && phase <= 5) {
            const auto drawWalkPage = [&](bool flag) {
                video_.selectPages(flag ? HardwarePage::Page0 : HardwarePage::Page1,
                                   flag ? HardwarePage::Page1 : HardwarePage::Page0);
                drawMusha(state, false);
            };
            // A completed MAP_MOVE resets the runtime's flag for its next
            // invocation. Preserve the actual exiting page from this call.
            const bool completedMove = !state.yield &&
                state.ax == static_cast<int>(MushaStepStatus::PlaceEvent);
            const bool exitFlag = beforeMushaViewport.walk_vram_flag != completedMove;
            if (state.yield && walkRedrawDue)
                drawWalkPage(afterMushaViewport.walk_vram_flag);
            else if (completedMove)
                drawWalkPage(exitFlag);
            if (!state.yield) {
                // MAP_MOVE_EXIT -> VRAM98REDRAW(0) -> VRAM98STOP.
                const bool nextFlag = !exitFlag;
                drawWalkPage(nextFlag);
                if (nextFlag) drawWalkPage(false);
                video_.selectPages(HardwarePage::Page0, HardwarePage::Page0);
            }
        } else if (drawsViewport &&
            (!state.yield || mushaViewportChanged || walkRedrawDue) &&
            mushaRuntime_.active()) {
            if (function == 1) writeVariable(state, "PM2_MUSHA_BG_ANIME_COUNT", 0);
            drawMusha(state, false, (function == 5 || function == 8) && redrawMode == 2);
        }
        // WIDMUSYA's actual mode/draw operations, not the caller filename
        // or FLAG_BATLE, identify presentation handoff. Observe only after
        // completion. Selector 22 clears modes without deleting map data.
        if (!state.yield && (function == 1 || function == 6 ||
                            function == 8 || function == 16 || function == 22)) {
            ++mushaPresentationSerial_;
            // Host-only, serialized with existing checkpoint variables; no
            // PM-BASIC rule or native result consumes this observation.
            writeVariable(state, "PM2_HOST_MUSHA_DISPLAY", function == 22 ? 0 : 1);
        }
    });

    // BBC_SLCPOS only selects the logical selector/window area. The actual
    // mouse-coordinate call in the original PC-98 build is commented out for
    // the RPG map path, so retaining the coordinates is enough for the core
    // and gives the later text/input layer a source-backed handoff.
}

} // namespace pm2
