#include "pc98_script_session_shared.hpp"
#include "pc98_source_data_symbols.hpp"
#include "pm2/pc98_xline.hpp"

namespace pm2 {

void Pc98ScriptSession::registerNativesGameplay() {
    nativeApi_.registerFunction("SLCPOS", [this](PmBasicAbiState& state) {
        std::int32_t x = 0;
        std::int32_t y = 0;
        switch (static_cast<std::uint8_t>(state.ax)) {
        case 1: // SLCRPG_WID1X/Y
        case 2: // SLCRPG_WID2X/Y
            x = 66;
            y = 160;
            break;
        case 3: // BBC_SLCPOS_03N: only CPU AX/BX; MUSSET is commented out.
            return;
        case 4: // SLCMAIN_WID1X/Y
            x = 60;
            y = 180;
            break;
        case 5: // SLCMAIN_WID2X/Y
            x = 50;
            y = 100;
            break;
        case 6: // explicit coordinates in BX/CX.
            x = state.bx;
            y = state.cx;
            break;
        default:
            return;
        }
        writeVariable(state, "WID1X", x);
        writeVariable(state, "WID1Y", y);
        writeVariable(state, "PM2_SLCPOS_X", x);
        writeVariable(state, "PM2_SLCPOS_Y", y);
    });

    nativeApi_.registerFunction("CLENDER", [this](PmBasicAbiState& state) {
        // BBCTOOL3 CLENDER dispatches on AL.
        const auto operation = static_cast<std::uint8_t>(state.ax);
        const auto calendarX = state.bx;
        const auto calendarY = state.cx;
        updateCalendar(state, operation);
        if (operation == 6) { // WIDCLEN_SETUP -> PT_CLEND_LOC.
            writeVariable(state, "PM2_CALENDAR_X", calendarX);
            writeVariable(state, "PM2_CALENDAR_Y", calendarY);
            writeVariable(state, "PM2_CALENDAR_SOURCE_DRAWN", 0);
        } else if (operation == 1 || operation == 2) {
            // WIDCLEN_SET includes the frame; SHOW only refreshes values.
            (void)paintSourceCalendar(state, operation == 1);
        }
    });

    // KOSO/BBCTOOL3.ASM PP_PTBK/PTMD only update the process-wide parts
    // selection variables.  PTLD/PTLA then use that bank, clear/append its
    // decoded PT1 records, and PTX composes the selected record onto the
    // visible indexed PC-98 surface.  Keep these operations explicit so the
    // retail calls no longer pass through NativeApi's generic fallback.
    nativeApi_.registerFunction("PTBK", [this](PmBasicAbiState& state) {
        writeVariable(state, "MY_PUT_BANK", state.ax);
        if (state.callOrigin != PmBasicAbiCallOrigin::Source) selectedPatternBank_ = state.ax;
        // PTBK does not clear the visible surface or alter MY_PUT_MODE.
        // Changing banks therefore preserves an already-composed frame.
        video_.legacyWritePage().selectedBank = selectedPatternBank_;
        writeVariable(state, "PM2_PTBK_BANK", selectedPatternBank_);
        writeVariable(state, "PM2_PTMD_MODE", ptmdOverlapMode_);
        writeVariable(state, "PM2_PT_ACTIVE", video_.legacyWritePage().active ? 1 : 0);
        writeStringVariable(state, "PM2_PT_SOURCE_SCRIPT", state.sourceScript);
        writeVariable(state, "PM2_PT_SOURCE_LINE",
                      static_cast<std::int32_t>(state.sourceLine));
    });
    nativeApi_.registerFunction("PTMD", [this](PmBasicAbiState& state) {
        ptmdOverlapMode_ = state.ax;
        writeVariable(state, "PM2_PTMD_MODE", ptmdOverlapMode_);
    });
    const auto withSourceBank = [this](NativeApi::Function operation) {
        return [this, operation = std::move(operation)](PmBasicAbiState& state) {
            if (state.callOrigin == PmBasicAbiCallOrigin::Source) {
                selectedPatternBank_ = readVariable(state, "MY_PUT_BANK");
                video_.legacyWritePage().selectedBank = selectedPatternBank_;
                writeVariable(state, "PM2_PTBK_BANK", selectedPatternBank_);
            }
            if (state.callOrigin != PmBasicAbiCallOrigin::Source ||
                validPatternBank(selectedPatternBank_)) {
                operation(state);
                return;
            }

            // BNKNUM_OVER sets FLAGERROR and supplies bank zero's addresses.
            // MY_PUT_BANK retains the requested number for the next call.
            writeVariable(state, "FLAGERROR", 121);
            const auto requestedBank = std::exchange(selectedPatternBank_, 0);
            try {
                operation(state);
            } catch (...) {
                selectedPatternBank_ = requestedBank;
                throw;
            }
            selectedPatternBank_ = requestedBank;
        };
    };
    nativeApi_.registerFunction("PTLD", withSourceBank([this](PmBasicAbiState& state) {
        (void)loadPattern(state, false);
    }));
    nativeApi_.registerFunction("PTLA", withSourceBank([this](PmBasicAbiState& state) {
        (void)loadPattern(state, true);
    }));
    nativeApi_.registerFunction("PTCLR", withSourceBank([this](PmBasicAbiState& state) {
        clearPattern(state);
    }));
    nativeApi_.registerFunction("PTX", withSourceBank([this](PmBasicAbiState& state) {
        writeVariable(state, "PM2_PT_LAST_FUNCTION", 0);
        blitPattern(state, false, false, -1, -1, -1, -1, -1, true);
    }));
    nativeApi_.registerFunction("PTM", withSourceBank([this](PmBasicAbiState& state) {
        writeVariable(state, "PM2_PT_LAST_FUNCTION", 1);
        blitMaskedPattern(state, false);
    }));
    nativeApi_.registerFunction("PTF", withSourceBank([this](PmBasicAbiState& state) {
        writeVariable(state, "PM2_PT_LAST_FUNCTION", 2);
        blitPattern(state, false, true, 0, -1, -1, -1, -1, true);
    }));
    nativeApi_.registerFunction("PTMF", withSourceBank([this](PmBasicAbiState& state) {
        writeVariable(state, "PM2_PT_LAST_FUNCTION", 3);
        blitMaskedPattern(state, true);
    }));
    nativeApi_.registerFunction("PTMFX", withSourceBank([this](PmBasicAbiState& state) {
        // BBCTOOL3 PTMFX wraps a masked offset put with C1PLSVIW/C1PLSVWS
        // around a temporary source-local crop: DX/SI are origin in byte-column/
        // scanline units and DI/BP are crop width/height. The crop is restored
        // before returning, so only the diagnostic arguments remain active.
        writeVariable(state, "PM2_PT_LAST_FUNCTION", 4);
        writeVariable(state, "PM2_PT_CLIP_ACTIVE", 1);
        writeVariable(state, "PM2_PT_CLIP_X", state.dx);
        writeVariable(state, "PM2_PT_CLIP_Y", state.si);
        writeVariable(state, "PM2_PT_CLIP_WIDTH", state.di);
        writeVariable(state, "PM2_PT_CLIP_HEIGHT", state.bp);
        blitMaskedPattern(state, true, true);
        writeVariable(state, "PM2_PT_CLIP_ACTIVE", 0);
    }));
    nativeApi_.registerFunction("PTGT", withSourceBank([this](PmBasicAbiState& state) {
        // KS2TBL TBLPATSEG/TOP/END: #16 is the final 13000 bytes of
        // PROCWRK; #18 is the final 16000 bytes of TEXTBUF. SSCOOK's
        // SINSACYU saves two CRT rectangles here, while PARTBUF is live.
        // These banks cannot compete for the generic PARTBUF locator.
        // Keep their CRT captures in the same bank-owned PT1 representation
        // used by WIDAREA_BACK; enforce their own source capacity.
        if (!patternDrawTarget_ &&
            (selectedPatternBank_ == 16 || selectedPatternBank_ == 18)) {
            const auto xBytes = state.ax, y = state.bx;
            const auto widthBytes = state.cx, height = state.dx;
            const auto& surface = video_.legacyWritePage();
            writeVariable(state, "PM2_PT_LAST_FUNCTION", 5);
            writeVariable(state, "PM2_PT_CAPTURE_RECORD", -1);
            if (xBytes < 0 || y < 0 || widthBytes <= 0 || height <= 0 ||
                xBytes >= surface.width / 8 || y >= surface.height ||
                widthBytes > surface.width / 8 - xBytes ||
                height > surface.height - y) {
                setPatternOperationError(state, "PTGT capture rectangle is outside PC-98 VRAM");
                state.ax = 1;
                return;
            }
            const auto captureAllocationBytes = 12ULL + 4ULL * widthBytes * height;
            const auto capacity = selectedPatternBank_ == 16 ? 13000U : 16000U;
            auto& bank = selectedPatternBank();
            std::uint64_t used = 0;
            for (const auto& ref : bank.records) {
                if (ref.fileIndex >= bank.files.size() ||
                    ref.partIndex >= bank.files[ref.fileIndex].parts.size()) {
                    setPatternOperationError(state, "PTGT invalid festival bank record");
                    state.ax = 1;
                    return;
                }
                const auto recordBytes =
                    bank.files[ref.fileIndex].parts[ref.partIndex].recordSizeInBank();
                if (!recordBytes) {
                    setPatternOperationError(state, "PTGT bank record has no encoded size");
                    state.ax = 1;
                    return;
                }
                used += *recordBytes;
            }
            int record = -1;
            if (used + captureAllocationBytes + 2U > capacity ||
                !captureWindowBankRect(state, selectedPatternBank_, xBytes, y,
                                       widthBytes, height, record)) {
                setPatternOperationError(state, "PTGT selected festival bank is full");
                state.ax = 1;
                return;
            }
            writeVariable(state, "PM2_PT_RECORD", record);
            writeVariable(state, "PM2_PT_X", xBytes);
            writeVariable(state, "PM2_PT_Y", y);
            writeVariable(state, "PM2_PT_WIDTH", widthBytes * 8);
            writeVariable(state, "PM2_PT_HEIGHT", height);
            writeStringVariable(state, "PM2_PT_LAST_RESOURCE", bank.resources.back());
            writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", {});
            state.ax = 0;
            return;
        }
        capturePatternRect(state);
    }));
    nativeApi_.registerFunction("C1PATTPD", [this](PmBasicAbiState& state) {
        // PARTT2.ASM C1PATTPD searches for CX, then moves that part and the
        // remaining bank bytes to PRSTOP. In the flattened host model this
        // removes records [0, CX), retaining the selected record as new 0.
        // Build a compact replacement first so malformed references never
        // leave a half-reindexed bank behind.
        if (!validPatternBank(selectedPatternBank_)) {
            setPatternError(state, 121,
                            "C1PATTPD bank is outside BNKNUM tables");
            state.ax = 1;
            return;
        }
        auto& bank = selectedPatternBank();
        const auto firstRetained = state.cx;
        if (firstRetained < 0 ||
            static_cast<std::size_t>(firstRetained) >= bank.records.size()) {
            setPatternOperationError(
                state, "C1PATTPD start record is outside the selected PT1 bank");
            state.ax = 1;
            return;
        }

        std::vector<Pt1File> compactFiles;
        std::vector<std::string> compactResources;
        std::vector<PatternRecord> compactRecords;
        std::map<std::size_t, CapturedVram> compactCapturedFiles;
        std::set<std::size_t> compactLegacyCapturedFiles;
        std::map<std::size_t, std::size_t> compactFileIndex;
        std::map<std::pair<std::size_t, std::size_t>, std::size_t>
            compactPartIndex;
        for (auto record = bank.records.begin() + firstRetained;
             record != bank.records.end(); ++record) {
            if (record->fileIndex >= bank.files.size() ||
                record->partIndex >= bank.files[record->fileIndex].parts.size()) {
                setPatternOperationError(
                    state, "C1PATTPD record points outside decoded PT1 data");
                state.ax = 1;
                return;
            }

            auto [file, inserted] = compactFileIndex.emplace(
                record->fileIndex, compactFiles.size());
            if (inserted) {
                auto retainedFile = bank.files[record->fileIndex];
                retainedFile.parts.clear();
                compactFiles.push_back(std::move(retainedFile));
                compactResources.push_back(
                    record->fileIndex < bank.resources.size()
                        ? bank.resources[record->fileIndex]
                        : std::string{});
                const auto capture = bank.capturedFiles.find(record->fileIndex);
                if (capture != bank.capturedFiles.end()) {
                    compactCapturedFiles.emplace(file->second, capture->second);
                }
                if (bank.legacyCapturedFiles.contains(record->fileIndex)) {
                    compactLegacyCapturedFiles.insert(file->second);
                }
            }

            const auto oldPart = std::pair{record->fileIndex, record->partIndex};
            auto [part, newPart] = compactPartIndex.emplace(
                oldPart, compactFiles[file->second].parts.size());
            if (newPart) {
                compactFiles[file->second].parts.push_back(
                    bank.files[record->fileIndex].parts[record->partIndex]);
            }
            compactRecords.push_back(PatternRecord{file->second, part->second});
        }

        for (const auto& [original, compact] : compactFileIndex) {
            auto& file = compactFiles[compact];
            if (file.parts.size() != bank.files[original].parts.size()) {
                file.resourceSubset = true;
            }
        }
        bank.files = std::move(compactFiles);
        bank.resources = std::move(compactResources);
        bank.records = std::move(compactRecords);
        bank.capturedFiles = std::move(compactCapturedFiles);
        bank.legacyCapturedFiles = std::move(compactLegacyCapturedFiles);
        if (firstRetained != 0) {
            bank.generation = bank.generation ==
                                      std::numeric_limits<std::uint64_t>::max()
                                  ? 1U
                                  : bank.generation + 1U;
        }
        writeVariable(state, "PM2_PT_DELETED_PREFIX_COUNT", firstRetained);
        writeVariable(state, "PM2_PT_RECORD_COUNT",
                      static_cast<std::int32_t>(bank.records.size()));
        writeVariable(state, "PM2_PT_LAST_ERROR", 0);
        writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", {});
        state.ax = 0;
    });

    const auto setPaletteRecord = [this](PmBasicAbiState& state,
                                         std::int32_t table,
                                         std::int32_t record) {
        table = std::clamp(table, 0, 7);
        writeVariable(state, indexedName("PM2_PALET_RECORD", table),
                      std::clamp(record, 0, 15));
        palette_.selectedTarget = table;
        palette_.selectedRecord = record;
        auto& target = palette_.tables[static_cast<std::size_t>(table)];
        const auto revision = nextPc98PaletteRevision(target.revision);
        if (record >= 0 && record < 16 &&
            palette_.records[static_cast<std::size_t>(record)].active) {
            target =
                palette_.records[static_cast<std::size_t>(record)];
        } else {
            // PTPLT replaces the target before the requested external record
            // is decoded. If that record is unavailable, don't retain the
            // previous scene's colors on the target.
            target = Pc98PaletteTable{};
        }
        target.revision = revision;
    };
    nativeApi_.registerFunction("PTPLT", withSourceBank([this, setPaletteRecord](PmBasicAbiState& state) {
        const auto record = state.ax;
        const auto table = std::clamp(state.bx, 0, 7);
        auto& bank = selectedPatternBank();
        writeVariable(state, "PM2_PALET_RECORD", record);
        writeVariable(state, "PM2_PALET_TARGET", table);
        writeVariable(state, "PM2_PALET_TABLE", table);
        setPaletteRecord(state, table, record);
        Pc98PaletteTable decoded;
        std::string paletteError;
        if (record < 0 || record >= 16) {
            paletteError = "PC-98 PTPLT record is outside 0..15";
        } else if (static_cast<std::size_t>(record) >= bank.records.size()) {
            paletteError = "PC-98 PTPLT record is outside the selected PTBK bank";
        } else {
            const auto reference = bank.records[static_cast<std::size_t>(record)];
            if (reference.fileIndex >= bank.files.size() ||
                reference.partIndex >= bank.files[reference.fileIndex].parts.size()) {
                paletteError = "PC-98 PTPLT record points outside decoded PT1 data";
            } else {
                const auto resource = reference.fileIndex < bank.resources.size()
                                          ? bank.resources[reference.fileIndex]
                                          : std::string("PTGT-generated.PT1");
                const auto& part = bank.files[reference.fileIndex].parts[reference.partIndex];
                if (palette_.catalogResource != resource) {
                    palette_.records = {};
                }
                palette_.catalogResource = resource;
                palette_.lastResource = resource;
                if (!Pc98ResourceCatalog::decodePalette(resource, record, table,
                                                        part, decoded,
                                                        paletteError)) {
                    // A selected source record replaces the target's palette
                    // even when unsupported. Rendering must fail closed rather
                    // than silently reusing a previous or diagnostic table.
                    decoded = Pc98PaletteTable{};
                }
                if (paletteError.empty() && decoded.hasSourceHsb) {
                    const auto mode = readVariable(state, "PM2_P98F_DISPLAY_MODE");
                    decoded.active = true;
                    applyPc98PaletteOutputMode(decoded, mode);
                }
            }
        }
        const auto targetRevision =
            palette_.tables[static_cast<std::size_t>(table)].revision;
        if (paletteError.empty()) {
            decoded.revision = targetRevision;
            palette_.tables[static_cast<std::size_t>(table)] = std::move(decoded);
            palette_.records[static_cast<std::size_t>(record)] =
                palette_.tables[static_cast<std::size_t>(table)];
        } else {
            palette_.tables[static_cast<std::size_t>(table)] = Pc98PaletteTable{};
            palette_.tables[static_cast<std::size_t>(table)].revision =
                targetRevision;
            if (record >= 0 && record < 16) {
                palette_.records[static_cast<std::size_t>(record)] =
                    Pc98PaletteTable{};
            }
        }
        writeVariable(state, "PM2_PALETTE_ACTIVE", paletteError.empty() ? 1 : 0);
        writeStringVariable(state, "PM2_PALETTE_RESOURCE", palette_.lastResource);
        writeStringVariable(state, "PM2_PALETTE_LAST_ERROR_TEXT", paletteError);
    }));
    nativeApi_.registerFunction("PALET_SETONLY", [this](PmBasicAbiState& state) {
        const auto page = state.ax;
        const auto table = std::clamp(state.bx, 0, 7);
        writeVariable(state, "PM2_PALET_RECORD", page);
        writeVariable(state, "PM2_PALET_TARGET", table);
        writeVariable(state, "PM2_PALET_TABLE", table);
        stageResidentPaletteRecord(state, table, page);
        state.ax = page;
    });
    nativeApi_.registerFunction("PALET_SET", [this](PmBasicAbiState& state) {
        syncSourcePaletteSkipWords();
        const auto page = state.ax;
        writeVariable(state,"PM2_PICTUER_NUM",static_cast<std::uint16_t>(page));
        writeVariable(state, "PM2_PALET_RECORD", page);
        writeVariable(state, "PM2_PALET_TARGET", 0);
        writeVariable(state, "PM2_PALET_TABLE", 0);
        stageResidentPaletteRecord(state, 0, page);
        // NORMIN -> IED05EFC -> PLTINTSTP stops an unfinished overlap.
        stopMushaPaletteTransition();
        // PICTUER.ASM PT_PALET_SET invokes NORMIN; unlike SETONLY this
        // transfers the loaded source table into the live display registers.
        const auto written = commitSourceC1PlSet(palette_, palette_.tables[0],
                                                  priorClrRegisters(runtime_));
        writeVariable(state, "CLRCDE", written.lastCode);
        writeVariable(state, "CLRVEW", written.lastHsb.hue);
        writeVariable(state, "CLRCNS", written.lastHsb.saturation);
        writeVariable(state, "CLRBRI", written.lastHsb.brightness);
        writeVariable(state, "PM2_PC98_MESSAGE_MODE", 0);
        writeVariable(state, "PM2_PALETTE_COMMITTED_RECORD", page);
        writeVariable(state, "PM2_PALETTE_COMMITTED_VALID", 1);
    });

    nativeApi_.registerFunction("GG_LINE", [this](PmBasicAbiState& state) {
        // XLINE combines four OR/MASK plane writes into the low color nibble.
        int x0 = state.ax;
        int y0 = state.bx;
        const int x1 = state.cx;
        const int y1 = state.dx;
        const auto colorFlag = state.si;
        const auto color = static_cast<std::uint8_t>(colorFlag & 0x0f);
        // BBCTOOL3 GG_LINE selects ARAVRM directly (KS2TBL: physical
        // PC98VRAM_SEG_G0..G3). PIC(11)'s virtual pattern target is unrelated.
        auto& target = video_.legacyWritePage();
        const int sourceX0 = x0;
        const int sourceY0 = y0;
        std::int32_t changed = 0;
        pc98SourceXline(static_cast<std::uint16_t>(x0),
                        static_cast<std::uint16_t>(y0),
                        static_cast<std::uint16_t>(x1),
                        static_cast<std::uint16_t>(y1),
                        [&](std::uint16_t offset, unsigned bit) {
            const auto index = static_cast<std::size_t>(offset) * 8U + bit;
            if (index >= target.indexedPixels.size()) return;
            target.indexedPixels[index] = color;
            target.alpha[index] = 255U;
            ++changed;
        });
        target.active = true;
        target.sourceScript = state.sourceScript;
        target.sourceLine = state.sourceLine;
        writeVariable(state, "PM2_GG_LINE_X1", sourceX0);
        writeVariable(state, "PM2_GG_LINE_Y1", sourceY0);
        writeVariable(state, "PM2_GG_LINE_X2", x1);
        writeVariable(state, "PM2_GG_LINE_Y2", y1);
        writeVariable(state, "PM2_GG_LINE_COLOR_FLAG", colorFlag);
        writeVariable(state, "PM2_GG_LINE_COLOR_INDEX", color);
        writeVariable(state, "PM2_GG_LINE_PIXEL_COUNT", changed);
    });

    nativeApi_.registerFunction("PIC", [this](PmBasicAbiState& state) {
        // PICTUR dispatches on AL; the outer PIC wrapper compares the
        // entire REG_AX when deciding whether to return SI.
        const auto function = static_cast<std::uint8_t>(state.ax);
        if (function < 1U || function > 20U) return;
        const bool publishFacePointer = static_cast<std::uint16_t>(state.ax) == 14U;
        // Daughter selectors write the shared ARA planes themselves. A
        // legacy raster cache would flush its pre-call ARA001 pixels over them.
        std::optional<IndexedAraRasterCache> virtualRaster;
        if (function > 5)
            virtualRaster.emplace(video_, virtualBackground_, Pc98Ara::Ara001);
        writeVariable(state, "PM2_PIC_LAST_FUNCTION", function);
        writeVariable(state, "PM2_PIC_ARG1", state.bx);
        writeVariable(state, "PM2_PIC_ARG2", state.cx);
        writeVariable(state, "PM2_PIC_ARG3", state.dx);
        writeVariable(state, "PM2_PIC_ARG4", state.si);
        writeVariable(state, "PM2_PIC_ARG5", state.di);
        writeVariable(state, "PM2_PIC_ARG6", state.bp);
        writeVariable(state, "PM2_PIC_ACTIVE", 1);

        const auto copyRect = [this, &state](const RetailBackgroundState& source,
                                             RetailBackgroundState& target,
                                             int sourceXBytes, int sourceY,
                                             int targetXBytes, int targetY,
                                             int widthBytes, int height,
                                             int functionCode) {
            writeVariable(state, "PM2_PIC_COPY_FUNCTION", functionCode);
            writeVariable(state, "PM2_PIC_COPY_SOURCE_X", sourceXBytes);
            writeVariable(state, "PM2_PIC_COPY_SOURCE_Y", sourceY);
            writeVariable(state, "PM2_PIC_COPY_DEST_X", targetXBytes);
            writeVariable(state, "PM2_PIC_COPY_DEST_Y", targetY);
            writeVariable(state, "PM2_PIC_COPY_WIDTH", widthBytes);
            writeVariable(state, "PM2_PIC_COPY_HEIGHT", height);
            // MOVEVR exits before address calculation for a zero extent.
            if (widthBytes == 0 || height == 0) return;
            if (sourceXBytes < 0 || sourceY < 0 || targetXBytes < 0 || targetY < 0 ||
                widthBytes <= 0 || height <= 0 || source.width <= 0 ||
                source.height <= 0 || target.width <= 0 || target.height <= 0 ||
                source.indexedPixels.size() !=
                    static_cast<std::size_t>(source.width) *
                        static_cast<std::size_t>(source.height) ||
                source.alpha.size() != source.indexedPixels.size() ||
                target.indexedPixels.size() !=
                    static_cast<std::size_t>(target.width) *
                        static_cast<std::size_t>(target.height) ||
                target.alpha.size() != target.indexedPixels.size()) {
                throw Error("PIC copy arguments/surface are invalid");
            }
            if (widthBytes > source.width / 8 ||
                sourceXBytes > source.width / 8 - widthBytes ||
                widthBytes > target.width / 8 ||
                targetXBytes > target.width / 8 - widthBytes ||
                height > source.height || sourceY > source.height - height ||
                height > target.height || targetY > target.height - height) {
                throw Error("PIC copy rectangle is outside PC-98 VRAM");
            }
            // MOVEVR performs row-major, forward byte copies with DF=0. Keep
            // live aliasing for PIC(10): a rightward or downward self-copy can
            // read bytes written by an earlier REP MOVSB iteration. The four
            // indexed colour bits stand in for the four independent VRAM planes.
            Pc98VideoCommands::copyRect(
                source, target,
                Pc98ByteRect{Pc98ByteX{static_cast<std::uint32_t>(sourceXBytes)},
                             static_cast<std::uint32_t>(sourceY),
                             static_cast<std::uint32_t>(widthBytes),
                             static_cast<std::uint32_t>(height)},
                Pc98ByteX{static_cast<std::uint32_t>(targetXBytes)},
                static_cast<std::uint32_t>(targetY));
            target.sourceScript = state.sourceScript;
            target.sourceLine = state.sourceLine;
            writeVariable(state, "PM2_PIC_VIRTUAL_ACTIVE", virtualBackground_.active ? 1 : 0);
        };

        const auto fillBox = [this, &state](int x1Bytes, int y1, int x2Bytes, int y2,
                                            int color) {
            // PIC(18) ID_EFC_SET_VRM assigns SSEFC to ARAVRM, independently
            // of PIC(11)'s pattern destination SGR. Reject reversed rectangles
            // rather than emulate unsafe wrapped writes outside the surface.
            if (x1Bytes > x2Bytes || y1 > y2) return;
            auto& target = video_.legacyWritePage();
            if (target.width <= 0 || target.height <= 0 ||
                target.indexedPixels.size() !=
                    static_cast<std::size_t>(target.width) *
                        static_cast<std::size_t>(target.height) ||
                target.alpha.size() != target.indexedPixels.size()) {
                return;
            }
            const auto byteWidth = inclusiveGraphExtent(x1Bytes, x2Bytes);
            const auto leftPixels = toGraphPixelPoint({x1Bytes, 0});
            const auto rightExclusiveBytes = resolveGraphDestination(
                DestinationMode::CallerPlusPartHeader, {x2Bytes, 0}, {1, 0});
            const auto rightExclusivePixels = rightExclusiveBytes
                ? toGraphPixelPoint(*rightExclusiveBytes)
                : std::nullopt;
            if (!byteWidth || !leftPixels || !rightExclusivePixels) return;

            const int rightmost = std::max(0, target.width - 1);
            const int bottommost = std::max(0, target.height - 1);
            const auto rightInclusive =
                static_cast<std::int64_t>(rightExclusivePixels->xPixels) - 1;
            if (rightInclusive < 0 || leftPixels->xPixels >= target.width ||
                y2 < 0 || y1 >= target.height) {
                return;
            }
            const int left = static_cast<int>(std::clamp<std::int64_t>(
                leftPixels->xPixels, 0, rightmost));
            const int right = static_cast<int>(std::clamp<std::int64_t>(
                rightInclusive, 0, rightmost));
            const int top = std::clamp(y1, 0, bottommost);
            const int bottom = std::clamp(y2, 0, bottommost);
            if (*byteWidth <= 0 || left > right || top > bottom) return;
            const auto value = static_cast<std::uint8_t>(color & 0x0f);
            for (int y = top; y <= bottom; ++y) {
                for (int x = left; x <= right; ++x) {
                    const auto index = static_cast<std::size_t>(y) *
                                           static_cast<std::size_t>(target.width) +
                                       static_cast<std::size_t>(x);
                    target.indexedPixels[index] = value;
                    target.alpha[index] = 255U;
                }
            }
            target.active = true;
            target.sourceScript = state.sourceScript;
            target.sourceLine = state.sourceLine;
        };
        const auto drawHorizontalLine = [this, &state](int x1, int x2, int y,
                                                       int thickness, int color,
                                                       bool patterned,
                                                       int pattern) {
            if (thickness <= 0) return;
            if (x1 > x2) std::swap(x1, x2);
            const int left = std::max(x1, 0);
            const bool virtualDestination = readVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL") != 0;
            const auto& surface = virtualDestination ? virtualBackground_ : video_.legacyWritePage();
            const int right = std::min(x2, surface.width - 1);
            const int top = std::max(y, 0);
            const int bottom = std::min(y + thickness - 1, surface.height - 1);
            if (left > right || top > bottom) return;

            auto& target = virtualDestination ? virtualBackground_ : video_.legacyWritePage();
            const auto value = static_cast<std::uint8_t>(color & 0x0f);
            auto rowPattern = static_cast<std::uint8_t>(pattern & 0xff);
            const int skippedRows = (top - y) % 8;
            for (int skipped = 0; patterned && skipped < skippedRows; ++skipped) {
                rowPattern = static_cast<std::uint8_t>(
                    (rowPattern >> 1U) | ((rowPattern & 1U) << 7U));
            }
            std::size_t changed = 0;
            for (int row = top; row <= bottom; ++row) {
                for (int x = left; x <= right; ++x) {
                    if (patterned &&
                        (rowPattern & (0x80U >> (x & 7))) == 0U) {
                        continue;
                    }
                    const auto index = static_cast<std::size_t>(row) *
                                           static_cast<std::size_t>(target.width) +
                                       static_cast<std::size_t>(x);
                    target.indexedPixels[index] = value;
                    target.alpha[index] = 255U;
                    ++changed;
                }
                if (patterned) {
                    rowPattern = static_cast<std::uint8_t>(
                        (rowPattern >> 1U) | ((rowPattern & 1U) << 7U));
                }
            }
            target.active = target.active || changed != 0U;
            target.sourceScript = state.sourceScript;
            target.sourceLine = state.sourceLine;
        };
        const auto writePaletteEntry = [this, &state](Pc98PaletteTable& target,
                                                       int colorCode,
                                                       Pc98Hsb sourceHsb) {
            if (colorCode < 0 || colorCode >= 16)
                throw Error("PIC palette color code is outside source bounds");
            const auto index = static_cast<std::size_t>(colorCode);
            const auto mode = readVariable(state, "PM2_P98F_DISPLAY_MODE");
            const auto hardware = pc98HardwareRgb4(
                sourceHsb, static_cast<std::uint8_t>(colorCode), mode);
            const auto hardwareMode = static_cast<Pc98HardwareMode>(mode);
            const auto rank = hardwareMode == Pc98HardwareMode::Bw
                                  ? pc98LcdLevel(sourceHsb)
                                  : 0U;
            const auto host = pc98Rgb4ToHostRgb8(hardware);
            target.colors[index] = Pc98Rgb{host.red, host.green, host.blue};
            target.hardwareColors[index] = hardware;
            target.lcdRanks[index] = rank;
            target.committedModes[index] = hardwareMode;
            if (target.hasSourceHsb) target.sourceHsb[index] = sourceHsb;
            target.revision = nextPc98PaletteRevision(target.revision);
        };

        switch (function) {
        case 1: { // ROOM_PIC selector used by TEST; P001..P006.
            (void)composeRoomPicture(state, state.bx, true);
            break;
        }
        case 2:
        case 3:
        case 4:
        case 5: {
            // PICTUER.ASM:588-603: 2/3 set GIRL_LL_MODE temporarily;
            // 2/4 call PT_GIRL_DAMEG, 3/5 call PT_GIRL_FULL directly.
            // The old composeGirl(state, function) selected unrelated WIDGIRL
            // operations (4/5 clear the wall). Preserve the guest registers.
            const auto saved = state.registers();
            (void)composeGirl(state, function <= 3 ? 7 : 3,
                              -1, -1, -1, -1, -1, -1, function);
            for (std::size_t i = 0; i < saved.size(); ++i)
                state.setRegister(i, saved[i]);
            writeVariable(state, "PM2_PIC_GIRL_MODE", function);
            break;
        }
        case 6: // source PIC(6): DLINEHBT, byte-aligned pattern rotates per row.
            drawHorizontalLine(state.bx, state.cx, state.dx, state.si, state.di,
                               true, state.bp);
            break;
        case 7: // source PIC(7): DLINEH, dot-X and inclusive endpoints.
            drawHorizontalLine(state.bx, state.cx, state.dx, state.si, state.di,
                               false, 0);
            break;
        case 8: // visible VRAM -> virtual VRAM
            writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 1);
            copyRect(video_.legacyWritePage(), virtualBackground_, state.bx, state.cx,
                     state.dx, state.si, state.di, state.bp, function);
            break;
        case 9: // virtual VRAM -> visible VRAM
            writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
            copyRect(virtualBackground_, video_.legacyWritePage(), state.bx, state.cx,
                     state.dx, state.si, state.di, state.bp, function);
            break;
        case 10: // virtual VRAM -> virtual VRAM
            writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 1);
            copyRect(virtualBackground_, virtualBackground_, state.bx, state.cx,
                     state.dx, state.si, state.di, state.bp, function);
            break;
        case 11: // VVRAM_SET: subsequent pattern puts target the virtual page.
            patternDrawTarget_ = true;
            writeVariable(state, "PM2_PIC_DRAW_TARGET", 1);
            break;
        case 12: // VRAM_SET: subsequent pattern puts target the visible page.
            patternDrawTarget_ = false;
            writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
            break;
        case 13: { // PIC13N -> KOSO2/OVLAP.ASM, virtual to visible.
            writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
            writeVariable(state, "PM2_PIC_OVERLAP_SOURCE_X", state.bx);
            writeVariable(state, "PM2_PIC_OVERLAP_SOURCE_Y", state.cx);
            writeVariable(state, "PM2_PIC_OVERLAP_DEST_X", state.dx);
            writeVariable(state, "PM2_PIC_OVERLAP_DEST_Y", state.si);
            writeVariable(state, "PM2_PIC_OVERLAP_WIDTH", state.di);
            writeVariable(state, "PM2_PIC_OVERLAP_HEIGHT", state.bp);
            writeStringVariable(state, "PM2_PIC_OVERLAP_SOURCE_SCRIPT", state.sourceScript);
            // 8086 OVLAP has exactly 4 outer x 4 inner mask passes, not a
            // single MOVEVR and not the PTMD overlap flag. VX coordinates
            // are graphics *byte* columns, with a four-plane bitwise mask.
            auto& source = virtualBackground_;
            auto& dest = video_.legacyWritePage();
            const auto valid = [](const RetailBackgroundState& page) {
                return page.width > 0 && page.height > 0 &&
                    page.indexedPixels.size() ==
                        static_cast<std::size_t>(page.width) * page.height &&
                    page.alpha.size() == page.indexedPixels.size();
            };
            const auto fits = [](int origin, int extent, int total) {
                return origin >= 0 && extent >= 0 && extent <= total &&
                       origin <= total - extent;
            };
            if (!valid(source) || !valid(dest) ||
                !fits(state.bx, state.di, source.width / 8) ||
                !fits(state.dx, state.di, dest.width / 8) ||
                !fits(state.cx, state.bp, source.height) ||
                !fits(state.si, state.bp, dest.height)) {
                throw Error("PIC(13) OVLAP source/destination bounds invalid");
            }
            if (state.di == 0 || state.bp == 0) {
                writeVariable(state, "PM2_PIC_OVERLAP_PENDING", 0);
                writeVariable(state, "PM2_PIC_OVERLAP_FRAMES_COPIED", 0);
                break;
            }
            // Source OVLAP_WAIT blocks between the 16 individual mask frames
            // (OVLP_TIME=6). In interactive mode expose each frame to the
            // host, resuming the *same* native call after its host wait. The
            // frame counter is persisted in ordinary PM-BASIC state so a
            // checkpoint does not replay previously painted masks.
            const bool wasPending =
                readVariable(state, "PM2_PIC_OVERLAP_PENDING") != 0;
            const int completed = wasPending
                ? readVariable(state, "PM2_PIC_OVERLAP_FRAMES_COPIED") : 0;
            if (completed < 0 || completed >= 16)
                throw Error("PIC(13) invalid saved OVLAP frame index");
            // OVLAP begins with TMVSET(0), so mask 0 is immediate. Each
            // later call first waits for the six-tick Timer1 value left by
            // the previous pass. A same-tick retry returns at this wait and
            // does not consume another mask or sample the source surface.
            if (interactive_ && completed > 0 &&
                readVariable(state, "PM2_TIMER1_REMAINING") > 0) {
                state.yield = true;
                state.repeatOnYield = true;
                state.yieldReason = "PIC(13) OVLAP frame pacing";
                return;
            }
            if (!wasPending) {
                writeVariable(state, "PM2_TIMER1_REMAINING", 0);
                writeVariable(state, "PM2_TIMER1_ACTIVE", 0);
            }
            writeVariable(state, "PM2_PIC_OVERLAP_PENDING", 1);
            // Stage the requested virtual-page rectangle in byte-column
            // coordinates. Each OVLAP frame updates only the selected color
            // plane bits in the visible page; composing whole indexed pixels
            // here would skip the source's four-plane color transitions.
            const auto sourceOrigin = toGraphPixelPoint({state.bx, state.cx});
            const auto destinationOrigin = toGraphPixelPoint({state.dx, state.si});
            const auto copyExtent = toGraphPixelPoint({state.di, 0});
            if (!sourceOrigin || !destinationOrigin || !copyExtent) {
                throw Error("PIC(13) byte coordinates exceed graph pixel range");
            }
            const int copyWidthPixels = copyExtent->xPixels;
            const auto aliasedSource = indexedAraSurface(video_, Pc98Ara::Ara001);
            const auto& aliasedPixels = aliasedSource.pixels();
            if (aliasedSource.width() != static_cast<std::uint32_t>(source.width) ||
                aliasedSource.height() != static_cast<std::uint32_t>(source.height) ||
                aliasedPixels.size() != source.indexedPixels.size()) {
                throw Error("PIC(13) OVLAP aliased source geometry changed");
            }
            std::vector<std::uint8_t> sourcePixels(
                static_cast<std::size_t>(copyWidthPixels) * state.bp);
            for (int row = 0; row < state.bp; ++row) {
                const auto from = static_cast<std::size_t>(state.cx + row) *
                                      static_cast<std::size_t>(source.width) +
                                  static_cast<std::size_t>(sourceOrigin->xPixels);
                const auto to = static_cast<std::size_t>(row) * copyWidthPixels;
                std::copy_n(aliasedPixels.begin() +
                                static_cast<std::ptrdiff_t>(from),
                            copyWidthPixels,
                            sourcePixels.begin() + static_cast<std::ptrdiff_t>(to));
            }
            for (int frameIndex = completed; frameIndex < 16; ++frameIndex) {
                applyPc98OverlapFrame(
                    sourcePixels, copyWidthPixels, state.di, state.bp,
                    dest.indexedPixels, dest.alpha, dest.width,
                    destinationOrigin->xPixels, state.si, frameIndex);
                writeVariable(state, "PM2_PIC_OVERLAP_FRAMES_COPIED", frameIndex + 1);
                dest.active = true;
                dest.sourceScript = state.sourceScript;
                dest.sourceLine = state.sourceLine;
                writeVariable(state, "PM2_TIMER1_REMAINING", 6);
                writeVariable(state, "PM2_TIMER1_ACTIVE", 1);
                if (interactive_ && frameIndex + 1 < 16) {
                    state.yield = true;
                    state.repeatOnYield = true;
                    state.yieldReason = "PIC(13) OVLAP frame pacing";
                    return;
                }
            }
            dest.active = true;
            dest.sourceScript = state.sourceScript;
            dest.sourceLine = state.sourceLine;
            writeVariable(state, "PM2_PIC_OVERLAP_PENDING", 0);
            break;
        }
        case 14: { // daughter face filename generator consumed by PTLA.
            // PT_FACE_GIRL_FLNM uses unsigned age and low-byte ADD AL,'A'.
            const bool young = static_cast<std::uint16_t>(state.bx) <= 13U;
            const auto faceByte = static_cast<std::uint8_t>(static_cast<std::uint8_t>(state.cx) + 'A');
            const auto filename = std::string(young ? "FACE10" : "FACE14") +
                                  static_cast<char>(faceByte);
            const auto resource = filename + ".PT1";
            // PICTUR_14N stores the resident age and the distinct portrait selector.
            writeVariable(state, "PM2_WD_GIRL_AGE", state.bx);
            writeVariable(state, "PM2_WD_FACE_GIRL", state.cx);
            writeVariable(state, "PM2_PIC_FACE_AGE", state.bx);
            writeVariable(state, "PM2_PIC_FACE", state.cx);
            writeStringVariable(state, "PM2_PIC_FACE_RESOURCE", resource);
            // PICTUER::PT_FACE_GIRL_FLNM uses STRS SI,"FACE10A" or
            // STRS SI,"FACE14A", then patches byte 6. The two writable
            // literal buffers belong to PICTUER, NOT to incoming REG_SI.
            // FACEOPEN has SI=R_FACE here; writing through it corrupts the
            // enemy's filename and the adjacent R_NAME in STRINGSTACK.
            const auto slot = young ? "__PM2_FACE10_FILENAME"
                                    : "__PM2_FACE14_FILENAME";
            if (state.writeStringVariable && state.setStringPointer) {
                state.writeStringVariable(slot, filename);
                if (publishFacePointer) {
                    state.setStringPointer("SI", slot, 0);
                    if (state.readVariable) state.si = state.readVariable("SI");
                }
            } else if (state.writeStringVariable && publishFacePointer) {
                state.writeStringVariable("SI", filename);
            }
            break;
        }
        case 15: { // source user text position/string.
            // PT_USER_VTXPRN receives DS:SI, not a host string cache.
            const auto text = state.callOrigin == PmBasicAbiCallOrigin::Source &&
                                  state.readGuestString
                ? state.readGuestString(static_cast<std::uint16_t>(state.si))
                : (!state.stringArguments.empty() ? state.stringArguments.front()
                                                   : readStringVariable(state, "SI"));
            writeVariable(state, "PM2_PIC_TEXT_ACTIVE", 1);
            writeVariable(state, "PM2_PIC_TEXT_X", state.bx);
            writeVariable(state, "PM2_PIC_TEXT_Y", state.cx);
            writeStringVariable(state, "PM2_PIC_TEXT", text);
            // VRTEXT uses SEGVT, not SSGR. PIC(11/12) only modify SSGR.
            auto& target = video_.legacyWritePage();
            const auto raster = Pc98VideoWid::rasterizeDirectVtxText(
                target, pc98GlyphAtlas_.get(), text, state.bx, state.cx,
                readVariable(state, "PM2_PIC_CHAR_SIZE"),
                static_cast<std::uint8_t>(readVariable(state, "PM2_PIC_CHAR_COLOR") & 15),
                readVariable(state, "PM2_PIC_CHAR_TYPE"));
            writeVariable(state, "PM2_PIC_TEXT_RASTERIZED", raster.success ? 1 : 0);
            writeStringVariable(state, "PM2_PIC_TEXT_RASTER_ERROR", raster.diagnostic);
            if (raster.success) { target.sourceScript = state.sourceScript; target.sourceLine = state.sourceLine; }
            break;
        }
        case 16:
            writeVariable(state, "PM2_PIC_CHAR_COLOR", state.bx);
            writeVariable(state, "PM2_PIC_CHAR_SIZE", state.cx);
            writeVariable(state, "PM2_PIC_CHAR_TYPE", state.dx);
            break;
        case 17: { // framed box; x/width use PC-98 byte columns.
            writeVariable(state, "PM2_PIC_FRAME_ACTIVE", 1);
            writeVariable(state, "PM2_PIC_FRAME_TYPE", state.bx);
            writeVariable(state, "PM2_PIC_FRAME_X", state.cx);
            writeVariable(state, "PM2_PIC_FRAME_Y", state.dx);
            writeVariable(state, "PM2_PIC_FRAME_WIDTH", state.si);
            writeVariable(state, "PM2_PIC_FRAME_HEIGHT", state.di);
            // PICTUER.ASM PIC(17) calls WID_FLAME_USER. That entry accepts
            // only AL=1; other frame types return without touching VRAM.
            if ((state.bx & 0xff) != 1 || state.si <= 0 || state.di <= 0) break;

            // WIDFREAM.ASM BASE_FLAME -> BOX_CALC -> JI_TEXT ->
            // WID_GAWA_1T. JI_TEXT first lays down W_COL6/W_COL7's rotating
            // checker, then GAWA paints the source's horizontal and vertical
            // highlight bands over it.
            auto& physical = video_.legacyWritePage();
            auto& target = readVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL") != 0
                ? virtualBackground_ : physical;
            const auto leftBytes = GraphBytePoint{state.cx, state.dx};
            const auto rightBytes = resolveGraphDestination(
                DestinationMode::CallerPlusPartHeader, leftBytes,
                {state.si, 0});
            const auto leftPoint = toGraphPixelPoint(leftBytes);
            const auto rightPoint = rightBytes
                ? toGraphPixelPoint(*rightBytes)
                : std::nullopt;
            if (!leftPoint || !rightPoint || target.width <= 0 ||
                target.height <= 0 ||
                target.indexedPixels.size() !=
                    static_cast<std::size_t>(target.width) *
                        static_cast<std::size_t>(target.height) ||
                target.alpha.size() != target.indexedPixels.size()) {
                break;
            }
            const auto left = static_cast<std::int64_t>(leftPoint->xPixels);
            const auto right = static_cast<std::int64_t>(rightPoint->xPixels);
            const auto top = static_cast<std::int64_t>(state.dx);
            const auto bottom = top + static_cast<std::int64_t>(state.di);
            const int x0 = static_cast<int>(std::clamp<std::int64_t>(
                left, 0, target.width));
            const int x1 = static_cast<int>(std::clamp<std::int64_t>(
                right, 0, target.width));
            bool changed = false;
            const auto putPixel = [&](std::int64_t x, std::int64_t y,
                                      std::uint8_t color) {
                if (x < 0 || x >= target.width || y < 0 || y >= target.height) return;
                const auto offset = static_cast<std::size_t>(y) *
                                        static_cast<std::size_t>(target.width) +
                                    static_cast<std::size_t>(x);
                target.indexedPixels[offset] = color;
                target.alpha[offset] = 255U;
                changed = true;
            };
            const auto drawHorizontal = [&](std::int64_t y,
                                            std::uint8_t color) {
                if (y < 0 || y >= target.height) return;
                for (int x = x0; x < x1; ++x) putPixel(x, y, color);
            };
            const auto drawVertical = [&](std::int64_t x,
                                          std::int64_t firstY,
                                          std::int64_t lastY,
                                          std::uint8_t color) {
                if (x < 0 || x >= target.width) return;
                for (std::int64_t y = std::max<std::int64_t>(0, firstY);
                     y <= std::min<std::int64_t>(target.height - 1, lastY); ++y) {
                    putPixel(x, y, color);
                }
            };

            // JI_TEXT/BOXMCH uses SSEFC, independently of SSDES lines.
            for (int y = std::max(0, state.dx); y < std::min<std::int64_t>(physical.height, bottom); ++y) {
                for (int x = std::max<std::int64_t>(0, left); x < std::min<std::int64_t>(physical.width, right); ++x) {
                    const auto offset = static_cast<std::size_t>(y) * physical.width + x;
                    physical.indexedPixels[offset] = ((x - left + y - top) & 1) == 0 ? 4U : 0U;
                    physical.alpha[offset] = 255U;
                    physical.active = true;
                }
            }

            // WID_GAWA: four top and bottom scanlines inside height.
            // W_COL4/1/2/3 are 0/15/8/7.
            drawHorizontal(top, 0U);
            drawHorizontal(top + 1, 15U);
            drawHorizontal(top + 2, 8U);
            drawHorizontal(top + 3, 7U);
            drawHorizontal(top + state.di - 4, 15U);
            drawHorizontal(top + state.di - 3, 8U);
            drawHorizontal(top + state.di - 2, 7U);
            drawHorizontal(top + state.di - 1, 0U);

            // WID_GAWA's DLINEV sequence: four left bands, then four right
            // bands. Preserve the source's progressively shortened spans.
            drawVertical(left, top, top + state.di - 1, 0U);
            drawVertical(left + 1, top + 1, top + state.di - 2, 15U);
            drawVertical(left + 2, top + 2, top + state.di - 3, 8U);
            drawVertical(left + 3, top + 3, top + state.di - 4, 7U);
            drawVertical(right - 4, top + 3, top + state.di - 4, 15U);
            drawVertical(right - 3, top + 2, top + state.di - 3, 8U);
            drawVertical(right - 2, top + 1, top + state.di - 2, 7U);
            drawVertical(right - 1, top, top + state.di - 1, 0U);

            // WID_GAWA_1T -> WID_KAZA2N calls PT_FRM_KAZARI for FXKAZA
            // records 8..11. The right corners start two byte columns before
            // the requested width; the bottom corners sit four scanlines up.
            // PT_P_KAZARI assigns SSGR to ARAVRM before each corner.
            patternDrawTarget_ = false;
            writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
            // PT_P_KAZARI selects the resident BNK_CLEND, not a fresh file.
            // Native initialization of this bank is lazy: append FXKAZA
            // only to the known intact, incomplete initial prefix.
            auto cornerState = state;
            selectedPatternBank_ = 15;
            const auto* cornerBank = findPatternBank(15);
            if (!cornerBank && provider_.resources().has("FXKAZA.PT1")) {
                (void)ensureRpgCalendarBank(cornerState);
                cornerBank = findPatternBank(15);
            }
            if (cornerBank && cornerBank->records.size() == 61 &&
                cornerBank->records[60].fileIndex < cornerBank->resources.size() &&
                cornerBank->resources[cornerBank->records[60].fileIndex] == "FXUNIT.PT1" &&
                provider_.resources().has("FXKAZA.PT1")) {
                (void)loadGeneratedPattern(cornerState, "FXKAZA.PT1", true);
            }
            const std::array<int, 4> cornerX{
                state.cx, state.cx + state.si - 2,
                state.cx + state.si - 2, state.cx};
            const std::array<int, 4> cornerY{
                state.dx, state.dx, state.dx + state.di - 5, state.dx + state.di - 5};
            for (int i = 0; i < 4; ++i) {
                cornerState.ax = cornerX[i];
                cornerState.bx = cornerY[i];
                cornerState.cx = 69 + i; // P_NUM_FXKAZA (61) + KAZA_PT_NUM (8).
                writeVariable(state, "PM2_PICTUER_NUM", cornerState.cx);
                blitPattern(cornerState, false, false, 0);
            }
            selectedPatternBank_ = 15; // PT_P_KAZARI leaves BNK_CLEND selected.
            physical.selectedBank = 15;
            writeVariable(state,"PM2_PTBK_BANK",15);
            physical.active = true;
            physical.sourceScript = state.sourceScript;
            physical.sourceLine = state.sourceLine;
            target.active = target.active || changed;
            if (changed) {
                target.sourceScript = state.sourceScript;
                target.sourceLine = state.sourceLine;
            }
            break;
        }
        case 18:
            writeVariable(state, "PM2_PIC_BOX_ACTIVE", 1);
            writeVariable(state, "PM2_PIC_BOX_X1", state.bx);
            writeVariable(state, "PM2_PIC_BOX_Y1", state.cx);
            writeVariable(state, "PM2_PIC_BOX_X2", state.dx);
            writeVariable(state, "PM2_PIC_BOX_Y2", state.si);
            writeVariable(state, "PM2_PIC_BOX_COLOR", state.di);
            fillBox(state.bx, state.cx, state.dx, state.si, state.di);
            break;
        case 19: {
            // PICTUER.ASM PIC(19) stores these source globals before calling
            // C1SETCLR. Later palette effects (for example COLFUL/EFC(5/6))
            // consume the same globals, so a one-shot register write must
            // still leave their values visible to the script runtime.
            writeVariable(state, "CLRCDE", state.bx);
            writeVariable(state, "CLRVEW", state.cx);
            writeVariable(state, "CLRCNS", state.dx);
            writeVariable(state, "CLRBRI", state.si);
            writeVariable(state, "PM2_PIC_PALETTE_CODE", state.bx);
            writeVariable(state, "PM2_PIC_PALETTE_COLOR", state.cx);
            writeVariable(state, "PM2_PIC_PALETTE_CONTRAST", state.dx);
            writeVariable(state, "PM2_PIC_PALETTE_BRIGHTNESS", state.si);
            // PICTUER.ASM PIC(19) -> V98SETCLR emits the selected GDC
            // palette-register write. It does not edit any C1PL1PUT work
            // table; PIC(20) is the separate table-only operation.
            // C1SETCLR writes hardware independently of PT1 staging metadata.
            palette_.committedDisplay.active = true;
            palette_.committedDisplay.hasSourceHsb = true;
            {
                writePaletteEntry(
                    palette_.committedDisplay, state.bx,
                    Pc98Hsb{static_cast<std::uint16_t>(state.cx),
                            static_cast<std::uint16_t>(state.dx),
                            static_cast<std::uint16_t>(state.si)});
            }
            break;
        }
        case 20: {
            // PIC(20) updates CLRVEW/CLRCNS/CLRBRI before C1PL1PUT but does
            // not write CLRCDE. Preserve that distinction for later effects.
            writeVariable(state, "CLRVEW", state.dx);
            writeVariable(state, "CLRCNS", state.si);
            writeVariable(state, "CLRBRI", state.di);
            writeVariable(state, "PM2_PIC_PALETTE_TABLE", state.bx);
            writeVariable(state, "PM2_PIC_PALETTE_CODE", state.cx);
            writeVariable(state, "PM2_PIC_PALETTE_COLOR", state.dx);
            writeVariable(state, "PM2_PIC_PALETTE_CONTRAST", state.si);
            writeVariable(state, "PM2_PIC_PALETTE_BRIGHTNESS", state.di);
            if (state.bx < 0 ||
                state.bx >= static_cast<int>(palette_.tables.size())) {
                throw Error("PIC palette table is outside source bounds");
            }
            // PICTUR_20N -> C1PL1PUT: CX indexes one of the two eight-WORD
            // PALET storage blocks. The hardware color number is NOT CX.
            // The source never consults PLTNUM for this write.
            if (state.cx < 0 || state.cx >= 16) {
                throw Error("PIC palette slot exceeds native PALET storage");
            }
            const auto slot = static_cast<std::uint16_t>(state.cx);
            auto& destination = palette_.tables[static_cast<std::size_t>(state.bx)];
            const Pc98Hsb color{
                static_cast<std::uint16_t>(state.dx),
                static_cast<std::uint16_t>(state.si),
                static_cast<std::uint16_t>(state.di)};
            // The helper transcribes the real four-word-array store; the
            // native entry writer also updates derived RGB and revision.
            Pc98HsbPalette sourceBytes = destination.sourceHsb;
            if (!asm98::c1pl1put(sourceBytes, slot, color)) {
                throw Error("PIC source palette storage offset exceeds model");
            }
            const auto physicalColor = asm98::kSourcePaletteCodeOrder[slot];
            writePaletteEntry(destination, physicalColor,
                              sourceBytes[physicalColor]);
            break;
        }
        default:
            break; // unreachable after AL range guard
        }
        writeStringVariable(state, "PM2_PIC_SOURCE_SCRIPT", state.sourceScript);
        writeVariable(state, "PM2_PIC_SOURCE_LINE",
                      static_cast<std::int32_t>(state.sourceLine));
    });

    nativeApi_.registerFunction("FFDISK", [this](PmBasicAbiState& state) {
        // BBCTOOL2.ASM uses a WORD jump table; an out-of-range selector
        // never invokes a disk function or BBERROR_FAR. Keep the host AX on
        // that path (the original incoming physical CPU AX is not modelled).
        const auto operation = static_cast<std::uint16_t>(state.ax);
        if (operation < 1U || operation > 5U) return;
        const auto slotWord = static_cast<std::uint16_t>(state.bx);
        // PARADISK MAKE_FLNAME copies the last two DECSTR digits into F1xx.
        // It also overwrites BUFFER even if the subsequent file check fails.
        const auto slot = operation <= 3U ? static_cast<std::int32_t>(slotWord % 100U) : state.bx;
        if (operation <= 3U) {
            // PARADISK stores the full input WORD before MAKE_FLNAME takes
            // the last two decimal digits. Keep it even on missing files.
            writeVariable(state, "DAT_NUMBER", slotWord);
            const auto filename = classicSlotPath(slot).filename().string();
            writeStringVariable(state, "PM2_DISK_FILENAME", filename);
        }
        if (operation <= 3U && state.callOrigin == PmBasicAbiCallOrigin::Source && state.writeStringVariable)
            state.writeStringVariable("__PM2_VALSTR", asm98::decimalBufferWrites(slotWord, asm98::DecimalBufferMode::Raw));
        writeVariable(state, "PM2_DISK_LAST_OPERATION", operation);
        writeVariable(state, "PM2_DISK_LAST_SLOT", slot);

        const auto finish = [this, &state](std::int32_t result) {
            state.ax = result;
            writeVariable(state, "PM2_DISK_LAST_RESULT", result);
        };
        const auto fail = [this, &state, &finish]() {
            writeVariable(state, "FLAGERROR", 101);
            finish(1);
        };
        const auto nameBuffer = [](const auto& save) {
            std::string result;
            result.reserve(40U);
            const auto append = [&result](const auto& field) {
                for (const auto byte : field) {
                    result.push_back(static_cast<char>(byte));
                }
                result.push_back('\0');
                result.push_back('\0');
            };
            append(save.daughterName);
            append(save.familyName);
            return result;
        };
        const auto publishSlot = [this, &state, &nameBuffer](
                                     std::int32_t number,
                                     const auto& save,
                                     bool returnRegisters) {
            if (number >= 1 && number <= 10) {
                writeVariable(state, indexedName("PM2_DISK_SLOT_OCCUPIED", number), 1);
                writeVariable(state, indexedName("PM2_DISK_SLOT_YEAR", number),
                              save.saveYear);
                writeVariable(state, indexedName("PM2_DISK_SLOT_MONTH", number),
                              save.saveMonth);
                writeVariable(state, indexedName("PM2_DISK_SLOT_WEEK", number),
                              save.saveWeekday);
                writeVariable(state, indexedName("PM2_DISK_SLOT_DAY", number),
                              save.saveDay);
                writeStringVariable(state, indexedName("PM2_DISK_SLOT_NAME", number),
                                    nameBuffer(save));
            }
            if (!returnRegisters) {
                return;
            }
            // HEADER_GET writes four persistent DATA words before the
            // wrapper copies them to the BASIC registers.
            writeVariable(state, "HD_YEAR", save.saveYear);
            writeVariable(state, "HD_MONTH", save.saveMonth);
            writeVariable(state, "HD_WEEK", save.saveWeekday);
            writeVariable(state, "HD_DAY", save.saveDay);
            state.bx = save.saveYear;
            state.cx = save.saveMonth;
            state.dx = save.saveWeekday;
            state.si = save.saveDay;
            const auto buffer = nameBuffer(save);
            // PARADISK::HEADER_GET returns the actual shared STR_BUFF address.
            // The record contains embedded NUL words; it is not one C string.
            writeStringVariable(state, "__PM2_STR_BUFF", buffer);
            if (state.writeGuestByte) {
                for (std::size_t i = 0; i < buffer.size(); ++i)
                    state.writeGuestByte(static_cast<std::uint16_t>(kPc98SharedStrBufferAddress + i),
                                         static_cast<std::uint8_t>(buffer[i]));
            }
            // This is a numeric far-call result, not a typed BASIC string
            // assignment. SDAT_NAME=DI must preserve the original address.
            writeVariable(state, "DI", kPc98SharedStrBufferAddress);
            state.di = readVariable(state, "DI");
        };
        const auto clearSlot = [this, &state](std::int32_t number) {
            if (number < 1 || number > 10) {
                return;
            }
            writeVariable(state, indexedName("PM2_DISK_SLOT_OCCUPIED", number), 0);
            writeVariable(state, indexedName("PM2_DISK_SLOT_YEAR", number), 0);
            writeVariable(state, indexedName("PM2_DISK_SLOT_MONTH", number), 0);
            writeVariable(state, indexedName("PM2_DISK_SLOT_WEEK", number), 0);
            writeVariable(state, indexedName("PM2_DISK_SLOT_DAY", number), 0);
            writeStringVariable(state, indexedName("PM2_DISK_SLOT_NAME", number), {});
        };

        switch (operation) {
        case 1: { // PDISK_SAVE: AX=0 normal, AX=1 error.
            // DOS resolves the source's uppercase F1xx.GNX name without case
            // sensitivity. Reuse a case-variant imported save on hosts whose
            // filesystem is case-sensitive instead of creating a second
            // logical copy of the same slot.
            try {
                const auto path = existingClassicSlotPath(slot).value_or(
                    classicSlotPath(slot));
                if (path.empty()) {
                    fail();
                    break;
                }
                if (const auto parent = path.parent_path(); !parent.empty())
                    std::filesystem::create_directories(parent);
                Pc98SaveData save;
                if (!exportClassicSave(save)) {
                    fail();
                    break;
                }
                Pc98SaveFile::write(path, save);
                classicSaveTemplate_ = save;
                publishSlot(slot, save, false);
                finish(0);
            } catch (const std::exception&) {
                fail();
            }
            break;
        }
        case 2: { // PDISK_LOAD: AX=0 normal, 1 error, 101 absent.
            try {
                const auto path = existingClassicSlotPath(slot);
                if (!path) {
                    clearSlot(slot);
                    finish(101);
                    break;
                }
                const auto save = Pc98SaveFile::read(*path);
                if (!applyClassicSaveFields(save)) {
                    fail();
                    break;
                }
                publishSlot(slot, save, false);
                // A classic save has no live field presentation context.
                writeVariable(state, "PM2_HOST_MUSHA_DISPLAY", 0);
                ++hostLoadSerial_;
                finish(0);
            } catch (const std::exception&) {
                fail();
            }
            break;
        }
        case 3: { // PDISK_CHECK: metadata only; VM gameplay is untouched.
            try {
                const auto path = existingClassicSlotPath(slot);
                if (!path) {
                    clearSlot(slot);
                    finish(101);
                    break;
                }
                const auto header = Pc98SaveFile::readHeader(*path);
                publishSlot(slot, header, true);
                finish(0);
            } catch (const std::exception&) {
                fail();
            }
            break;
        }
        case 4: { // DKCQFD: installed-data $FS flag.
            const auto skipped = provider_.resources().index().floppySkip() ? 1 : 0;
            writeVariable(state, "PM2_DISK_FLOPPY_SKIP", skipped);
            finish(skipped);
            break;
        }
        case 5: { // DKCDSKCK: excluded physical floppy-drive selection.
            writeVariable(state, "PM2_DISK_SELECTED_DRIVE", -1);
            if (provider_.resources().index().floppySkip()) {
                // The supplied installed editions take the $FS branch and
                // never call DKCDSKCK. Keep its no-drive result if a script
                // invokes it directly despite that branch.
                finish(-1);
                break;
            }
            throw Error("FFDISK(5) physical floppy-drive selection is outside "
                        "the supported installed-edition path");

            /* Previous host-drive picker body, retained as reference only.
             * This path targets physical floppy installations and must not
             * run for the supported file-backed edition.
             *
             * if (slot < 1 || slot > 26) {
             *     writeVariable(state, "PM2_DISK_SELECTED_DRIVE", -1);
             *     finish(-1);
             *     break;
             * }
             * const auto key = indexedName("PM2_DISK_DRIVE_FOR",
             *                              static_cast<std::size_t>(slot));
             * auto drive = readVariable(state, key);
             * if (drive < 0 || drive > 3) {
             *     bool supplied = false;
             *     if (!dialogSelections_.empty()) {
             *         drive = dialogSelections_.front();
             *         dialogSelections_.pop_front();
             *         supplied = true;
             *     } else if (dialogSelection_) {
             *         drive = *dialogSelection_;
             *         dialogSelection_.reset();
             *         supplied = true;
             *     }
             *     if (!supplied && interactive_) {
             *         state.yield = true;
             *         state.yieldReason = "FFDISK physical drive selection";
             *         state.repeatOnYield = true;
             *     }
             *     if (!supplied || drive < 0 || drive > 3) {
             *         drive = -1;
             *     } else {
             *         writeVariable(state, key, drive);
             *     }
             * }
             * writeVariable(state, "PM2_DISK_SELECTED_DRIVE", drive);
             * finish(drive);
             * break;
             */
        }
        default:
            fail();
            break;
        }
    });

    // The source implementation only stores the requested temporary
    // selection backing bank in WIDSBANK. It is not a visual operation, so it
    // belongs in the core variable space even while the window is deferred.
    nativeApi_.registerFunction("SLCTBAK", [this](PmBasicAbiState& state) {
        writeVariable(state, "WIDSBANK", state.ax);
    });

    // BBC_CK_GUARA uses a rounded-up percentage and returns both the bonus
    // tier (AX) and the adjusted wage/value (DX).  This is reached by every
    // retail work script, so leaving it to the no-op fallback changes the
    // activity result even when the surrounding PM-BASIC is valid.
    nativeApi_.registerFunction("CK_GUARA", [](PmBasicAbiState& state) {
        // BBC_CK_GUARA / CK_GUARA_PARSENT (BBCTOOL.ASM): all register
        // operands are 16-bit words; CMP/JB use *unsigned* order. The wage
        // computation is MUL CX; DIV 100; round UP; ADD CX, with a 16-bit
        // wrap on ADD, followed by a signed JGE minimum check.
        const auto count = static_cast<std::uint16_t>(state.ax);
        const auto base = static_cast<std::uint16_t>(state.bx);
        std::uint16_t percent = 0;
        int tier = 0;
        if (count == 0xffffU || (count >= 10U && count < 30U)) {
            tier = 1; percent = 20;
        } else if (count == 0xfffeU || (count >= 30U && count < 60U)) {
            tier = 2; percent = 44;
        } else if (count == 0xfffdU || (count >= 60U && count < 90U)) {
            tier = 3; percent = 73;
        } else if (count == 0xfffcU || count >= 90U) {
            tier = 4; percent = 108;
        } else {
            state.ax = 0;
            state.dx = static_cast<std::int16_t>(base);
            return;
        }
        const auto product = static_cast<std::uint32_t>(percent) * base;
        const auto quotient = product / 100U;
        if (quotient > 0xffffU)
            throw Error("CK_GUARA_PARSENT: original 8086 DIV quotient overflow");
        auto wage = static_cast<std::uint16_t>(
            quotient + (product % 100U != 0U ? 1U : 0U) + base);
        if (tier >= 2 && static_cast<std::int16_t>(wage) < tier + 1)
            wage = static_cast<std::uint16_t>(tier + 1);
        state.ax = tier;
        state.dx = static_cast<std::int16_t>(wage);
    });

    const auto readGold = [this](const PmBasicAbiState& state) {
        // GOLD_GIRL is the sole source-owned 32-bit balance.
        return readVariable(state, "GOLD_GIRL");
    };
    const auto writeGold = [this](PmBasicAbiState& state, std::int32_t value) {
        writeVariable(state, "GOLD_GIRL", value);
    };
    // PARACALC.ASM:922-997 uses ADD/SUB low WORD, ADC/SBB high
    // WORD with zero. AX is an unsigned magnitude, not a signed delta.
    // Keep the 32-bit accumulator's exact wrap before signed high-word
    // cap/floor checks; BBC_GOLDADD/SUB/SUB2 do not publish REG_AX.
    const auto goldAmount = [](const PmBasicAbiState& state) {
        return static_cast<std::uint32_t>(static_cast<std::uint16_t>(state.ax));
    };
    nativeApi_.registerFunction("GOLDADD", [readGold, writeGold, goldAmount](PmBasicAbiState& state) {
        const auto updated = static_cast<std::int32_t>(
            static_cast<std::uint32_t>(readGold(state)) + goldAmount(state));
        // PARAMETR.ASM GOLD_UPPER DD 100000000.
        writeGold(state, std::min<std::int32_t>(100000000, updated));
    });
    nativeApi_.registerFunction("GOLDSUB", [readGold, writeGold, goldAmount](PmBasicAbiState& state) {
        const auto updated = static_cast<std::int32_t>(
            static_cast<std::uint32_t>(readGold(state)) - goldAmount(state));
        writeGold(state, std::max<std::int32_t>(0, updated));
    });
    nativeApi_.registerFunction("GOLDSUB2", [readGold, writeGold, goldAmount](PmBasicAbiState& state) {
        const auto updated = static_cast<std::int32_t>(
            static_cast<std::uint32_t>(readGold(state)) - goldAmount(state));
        writeGold(state, updated);
    });
    nativeApi_.registerFunction("GOLDCMP", [readGold, goldAmount](PmBasicAbiState& state) {
        const auto gold = readGold(state);
        const auto requested = static_cast<std::int32_t>(goldAmount(state));
        // Signed high word first, then unsigned low word, exactly equivalent
        // to comparing the signed DWORD against the zero-extended AX.
        state.ax = requested == gold ? 1 : (requested > gold ? 2 : 3);
    });

    // These four arithmetic helpers are part of the common PM-BASIC ABI,
    // not game-specific conveniences.  Their exact 8086 implementations are
    // in the authoritative BBCTOOL.ASM (BBC_MOD/BBC_P1X100/BBC_P100PAR) and
    // the CK_LVL routine immediately below it.  Keeping them here prevents
    // the retail activity scripts from silently receiving the generic no-op
    // fallback when calculating wages, percentages, or training levels.
    // BBCTOOL.ASM BBC_ABS: signed WORD CMP/NEG, including 8000h wrap.
    // Only REG_AX is published. This is a native command, not an expression
    // builtin or a script-name workaround.
    nativeApi_.registerFunction("ABS", [](PmBasicAbiState& state) {
        const auto word = static_cast<std::uint16_t>(state.ax);
        state.ax = pc98SignedWordProjection(static_cast<std::uint16_t>(
            (word & 0x8000U) ? 0U - word : word));
    });
    nativeApi_.registerFunction("MOD", [](PmBasicAbiState& state) {
        // BBCTOOL.ASM BBC_MOD: CWD / IDIV BX; signed WORD remainder, including
        // the 8086 quotient-overflow trap instead of widening to host int32.
        const auto dividend = static_cast<std::int16_t>(state.ax);
        const auto divisor = static_cast<std::int16_t>(state.bx);
        if (divisor == 0) { state.ax = 0; return; }
        if (dividend == std::numeric_limits<std::int16_t>::min() && divisor == -1)
            throw Error("BBC_MOD: original 8086 IDIV quotient overflow");
        state.ax = static_cast<std::int16_t>(dividend % divisor);
    });
    nativeApi_.registerFunction("P1X100", [](PmBasicAbiState& state) {
        // BBCTOOL.ASM BBC_P1X100 uses *unsigned* MUL and DIV. A negative
        // PM-BASIC argument is a 16-bit bit pattern, not a signed product.
        const auto product = static_cast<std::uint32_t>(
            static_cast<std::uint16_t>(state.ax)) *
            static_cast<std::uint16_t>(state.bx);
        const auto quotient = product / 100U;
        if (quotient > 0xffffU)
            throw Error("BBC_P1X100: original 8086 DIV quotient overflow");
        state.ax = static_cast<std::int16_t>(quotient);
    });
    nativeApi_.registerFunction("P100PAR", [](PmBasicAbiState& state) {
        // BBCTOOL.ASM BBC_P100PAR: MOV DX,0; MOV AX,10000;
        // DIV REG_BX; MUL REG_AX; DIV 100. All are *unsigned WORD* operations.
        const auto base = static_cast<std::uint16_t>(state.bx);
        if (base == 0U) { state.ax = 100; return; }
        const auto factor = static_cast<std::uint32_t>(10000U / base);
        const auto product = factor * static_cast<std::uint16_t>(state.ax);
        const auto quotient = product / 100U;
        if (quotient > 0xffffU)
            throw Error("BBC_P100PAR: original 8086 DIV quotient overflow");
        state.ax = static_cast<std::int16_t>(quotient);
    });
    nativeApi_.registerFunction("CK_LVL", [](PmBasicAbiState& state) {
        // BBCTOOL.ASM BBC_CK_LVL branches using JBE (unsigned WORD).
        const auto count = static_cast<std::uint16_t>(state.ax);
        if (count <= 5U) {
            state.ax = 0;
            state.dx = state.bx;
        } else if (count <= 10U) {
            state.ax = 1;
            state.dx = state.cx;
        } else if (count <= 15U) {
            state.ax = 2;
            // The input DX threshold is consumed only after its value has
            // been copied to the result register by the original code.
            // The caller's argument register is not otherwise observable.
        } else {
            state.ax = 3;
            state.dx = state.si;
        }
    });

    // RANDAM/RAND999X are translated as complete source procedures, not
    // piecemeal formulas. The legacy runtime supplies QRDGET and publishes
    // REG_AX/IRND/RNDOLD according to the original routine's write set.
    const auto retailRandam = [this](std::int32_t maximum) {
        const auto call = asm98::randam(
            static_cast<std::uint16_t>(maximum),
            [this]() { return static_cast<std::uint16_t>(nextRandomSample()); });
        if (call.writesRndold) runtime_.setVariable("RNDOLD", call.rndold);
        return static_cast<std::int32_t>(call.ax);
    };
    const auto retailRand999 = [this](std::int32_t maximum) {
        const auto call = asm98::rand999x(
            static_cast<std::uint16_t>(maximum),
            [this]() { return static_cast<std::uint16_t>(nextRandomSample()); });
        if (call.writesRndold) runtime_.setVariable("RNDOLD", call.rndold);
        return static_cast<std::int32_t>(call.ax);
    };
    // RDM is a PM-BASIC local subroutine, not a KS2TBL native command.
    // Missing local labels must fault instead of being replaced by C++.
    nativeApi_.registerFunction("RANDAM", [this, retailRandam](PmBasicAbiState& state) {
        // ASM CMP CX,1 uses unsigned WORD comparison, not signed host int.
        const auto value = retailRandam(state.ax);
        state.ax = value;
        writeVariable(state, "IRND", value);
    });
    nativeApi_.registerFunction("IRAND2", [this](PmBasicAbiState& state) {
        const auto call = asm98::irand2(
            static_cast<std::uint16_t>(state.ax),
            static_cast<std::uint16_t>(state.bx),
            [this]() { return static_cast<std::uint16_t>(nextRandomSample()); });
        if (call.writesRndold) runtime_.setVariable("RNDOLD", call.rndold);
        state.ax = pc98SignedWordProjection(call.ax);
        writeVariable(state, "IRND", call.irnd);
    });
    nativeApi_.registerFunction("IRAND999X", [this, retailRand999](PmBasicAbiState& state) {
        // RAND999X clamps unsigned CX to 999 only after the <=1 check.
        const auto value = retailRand999(state.ax);
        state.ax = value;
        writeVariable(state, "IRND", value);
    });
    nativeApi_.registerFunction("IRNDPAR", [this](PmBasicAbiState& state) {
        const auto call = asm98::irndpar(
            static_cast<std::uint16_t>(state.ax),
            static_cast<std::uint16_t>(state.bx),
            [this]() { return static_cast<std::uint16_t>(nextRandomSample()); });
        if (!call) {
            throw Error("IRNDPAR source 16-bit DIV quotient overflow");
        }
        if (call->writesRndold) runtime_.setVariable("RNDOLD", call->rndold);
        state.ax = pc98SignedWordProjection(call->ax);
        writeVariable(state, "IRND", call->irnd);
    });

    nativeApi_.registerFunction("STRSCLEAR", [this](PmBasicAbiState& state) {
        // BBCTOOL.ASM:588-591 - only STRINGSTACKPNT is changed.
        // Neither guest stack bytes nor REG_AX/BX are invalidated.
        writeVariable(state, "PM2_STRINGSTACKPNT", asm98::bbcStrsclear(
            static_cast<std::uint16_t>(readVariable(state, "PM2_STRINGSTACKPNT"))));
        if (state.callOrigin != PmBasicAbiCallOrigin::Source)
            writeVariable(state, "PM2_STRINGSTACK_ERROR", 0);
    });
    nativeApi_.registerFunction("STRSTACK", [this](PmBasicAbiState& state) {
        // BBCTOOL.ASM:602-635: translate the 256-byte STRLENGTH scan,
        // unsigned capacity check and sequential STRSETZ byte writes.
        // Unlike a std::string snapshot, raw DS access preserves overlap.
        if (state.callOrigin == PmBasicAbiCallOrigin::Source &&
            state.readGuestByte && state.writeGuestByte) {
            const auto result = asm98::bbcStrstack(
                static_cast<std::uint16_t>(state.si),
                static_cast<std::uint16_t>(readVariable(state, "PM2_STRINGSTACKPNT")),
                static_cast<std::uint16_t>(readVariable(state, "STRINGSTACKMAX")),
                static_cast<std::uint16_t>(readVariable(state, "STRINGSTACKBUF")),
                static_cast<std::uint16_t>(readVariable(state, "NULSTRING")),
                state.readGuestByte, state.writeGuestByte,
                [this, &state](std::uint16_t bx, std::uint16_t cursor) {
                    writeVariable(state, "BX", bx);
                    writeVariable(state, "PM2_STRINGSTACKPNT", cursor);
                });
            writeVariable(state, "PM2_STRINGSTACK_ERROR", result.ax);
            if (result.ax != 0) writeVariable(state, "BX", result.bx);
            // BBCTOOL reloads REG_BX after copying; an overlapping raw
            // write may have changed that WORD in the meantime.
            state.bx = readVariable(state, "BX");
            state.ax = result.ax;
            return;
        }
        // Host-generated invocations with no guest memory are not the
        // PC-98 source ABI; retain the original high-level adapter.
        const auto source = !state.stringArguments.empty()
            ? state.stringArguments.front()
            : (state.readGuestString
                   ? state.readGuestString(static_cast<std::uint16_t>(state.si))
                   : readStringVariable(state, "SI"));
        const auto cursor = readVariable(state, "PM2_STRINGSTACKPNT");
        constexpr auto capacity =
            static_cast<std::int32_t>(kPc98SourceStringStackCapacity);
        const auto needed = source.size() + 1U;
        if (cursor < 0 || cursor > capacity ||
            needed > static_cast<std::size_t>(capacity - cursor)) {
            writeVariable(state, "PM2_STRINGSTACK_ERROR", 1);
            state.bx = kPc98NullStringAddress;
            writeVariable(state, "BX", state.bx);
            state.ax = 1;
            return;
        }
        const auto address = static_cast<PmGuestAddress>(
            kPc98SourceStringStackAddress + cursor);
        if (!state.writeGuestString)
            throw Error("STRSTACK requires guest string memory");
        state.writeGuestString(address, source);
        writeVariable(state, "PM2_STRINGSTACKPNT",
                      cursor + static_cast<std::int32_t>(needed));
        writeVariable(state, "PM2_STRINGSTACK_ERROR", 0);
        state.bx = address;
        writeVariable(state, "BX", address);
        state.ax = 0;
    });

    // TIMER1/TIMER2 are wrappers around the original V-SYNC timer2/timer3
    // services. Interactive/production sessions use the host's monotonic 60Hz
    // clock. Headless direct sessions retain a deterministic poll fallback so
    // source-backed unit tests never busy-wait on wall time.
    const auto setLogicalTimer = [this](PmBasicAbiState& state,
                                        const char* name,
                                        const char* activeName,
                                        const char* counterName) {
        const auto requested = state.callOrigin == PmBasicAbiCallOrigin::Source
            ? static_cast<std::int32_t>(static_cast<std::uint16_t>(state.ax))
            : std::max<std::int32_t>(0, state.ax);
        writeVariable(state, name, requested);
        writeVariable(state, activeName, requested > 0 ? 1 : 0);
        writeVariable(state, counterName, 0);
    };
    const auto finishLogicalTimer = [this](PmBasicAbiState& state,
                                           const char* name,
                                           const char* activeName,
                                           const char* counterName) {
        writeVariable(state, name, 0);
        writeVariable(state, activeName, 0);
        writeVariable(state, counterName,
                      readVariable(state, counterName) + 1);
    };
    nativeApi_.registerFunction("TIMER1", [setLogicalTimer](PmBasicAbiState& state) {
        setLogicalTimer(state, "PM2_TIMER1_REMAINING", "PM2_TIMER1_ACTIVE",
                        "PM2_TIMER1_CHECKS");
    });
    nativeApi_.registerFunction("TIMER2", [setLogicalTimer](PmBasicAbiState& state) {
        setLogicalTimer(state, "PM2_TIMER2_REMAINING", "PM2_TIMER2_ACTIVE",
                        "PM2_TIMER2_CHECKS");
    });
    const auto waitOnTimer1 = [this, finishLogicalTimer](PmBasicAbiState& state,
                                                         const char* counterName) {
        const auto remaining = std::max<std::int32_t>(
            0, readVariable(state, "PM2_TIMER1_REMAINING"));
        if (hostWaitResumeNative_ == "WAIT1") hostWaitResumeNative_.clear();
        if (interactive_ && remaining > 0) {
            state.yield = true;
            state.yieldReason = "WAIT1 timer wait";
            state.repeatOnYield = true;
            return;
        }
        finishLogicalTimer(state, "PM2_TIMER1_REMAINING", "PM2_TIMER1_ACTIVE",
                           "PM2_TIMER1_CHECKS");
        writeVariable(state, counterName,
                      readVariable(state, counterName) + 1);
    };
    nativeApi_.registerFunction("WAIT1", [waitOnTimer1](PmBasicAbiState& state) {
        waitOnTimer1(state, "PM2_WAIT1_COUNT");
    });
    nativeApi_.registerFunction(
        "__PM2_TEXT_TIMER",
        [this](PmBasicAbiState& state) {
            constexpr std::string_view nativeName = "__PM2_TEXT_TIMER";
            const auto shown = static_cast<std::uint16_t>(
                readVariable(state, "PM2_TX_SHOW_COUNT"));
            // WID_TEXT_TIMER calls TMVWAT, which sets VSYNCC. BASIC
            // TIMER1/WAIT1 instead operate on the independent VSYNC2.
            const auto requested = shown < 60 ? shown + 60 : shown;
            if (!state.retryingPendingCall) {
                writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", requested);
                writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", requested > 0 ? 1 : 0);
                writeVariable(state, "PM2_TX_TEXT_TIMER_CHECKS", 0);
            }
            if (hostWaitResumeNative_ == nativeName) hostWaitResumeNative_.clear();
            if (interactive_ && readVariable(state, "PM2_VSYNC_MAIN_REMAINING") > 0) {
                state.yield = true;
                state.yieldReason = "PC-98 text timer wait";
                state.repeatOnYield = true;
                return;
            }
            writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", 0);
            writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 0);
            writeVariable(state, "PM2_TX_TEXT_TIMER_CHECKS",
                          readVariable(state, "PM2_TX_TEXT_TIMER_CHECKS") + 1);
            writeVariable(state, "PM2_TX_TEXT_TIMER_COUNT",
                          readVariable(state, "PM2_TX_TEXT_TIMER_COUNT") + 1);
        });
    nativeApi_.registerFunction("WAIT2", [this, finishLogicalTimer](PmBasicAbiState& state) {
        const auto remaining = std::max<std::int32_t>(
            0, readVariable(state, "PM2_TIMER2_REMAINING"));
        if (hostWaitResumeNative_ == "WAIT2") hostWaitResumeNative_.clear();
        if (interactive_ && remaining > 0) {
            state.yield = true;
            state.yieldReason = "WAIT2 timer wait";
            state.repeatOnYield = true;
            return;
        }
        finishLogicalTimer(state, "PM2_TIMER2_REMAINING", "PM2_TIMER2_ACTIVE",
                           "PM2_TIMER2_CHECKS");
        writeVariable(state, "PM2_WAIT2_COUNT",
                      readVariable(state, "PM2_WAIT2_COUNT") + 1);
    });
    nativeApi_.registerFunction("TMCHK2", [this](PmBasicAbiState& state) {
        const auto callerAx = state.ax;
        const auto remaining = std::max<std::int32_t>(
            0, readVariable(state, "PM2_TIMER2_REMAINING"));
        // The source IRQ, not a status query, decrements VSYNC3. Interactive
        // sessions now advance the same remaining word for TIMER1/2/7.
        state.dx = remaining;
        if (remaining == 0) {
            state.ax = 1;
            writeVariable(state, "PM2_TIMER2_ACTIVE", 0);
        } else if (!interactive_) {
            // Retain bounded headless replay (no source clock supplied).
            state.ax = 0;
            writeVariable(state, "PM2_TIMER2_REMAINING", remaining - 1);
        } else {
            state.ax = 0;
        }
        // The assembly copies only DX into REG_DX. Its internal AX status
        // belongs to TMVCK3 and is discarded by the PM-BASIC wrapper.
        if (state.callOrigin == PmBasicAbiCallOrigin::Source) state.ax = callerAx;
        writeVariable(state, "PM2_TIMER2_CHECKS",
                      readVariable(state, "PM2_TIMER2_CHECKS") + 1);
    });
    nativeApi_.registerFunction("WAITU", [this](PmBasicAbiState& state) {
        // USERWAIT: MUSWAT (both released), then MSCMOV until either is down.
        // Explicit resume/ACK remains the keyboard/gamepad/replay extension.
        constexpr auto kHostAck = "PM2_USER_WAIT_HOST_ACK";
        constexpr auto kReleased = "PM2_USER_WAIT_MOUSE_RELEASED";
        const auto finish = [&](bool stopCursor = true) {
            if (stopCursor)
                writeVariable(state, "PM2_SOURCE_MOUSE_CURSOR_ACTIVE", 0);
            writeVariable(state, kHostAck, 0);
            writeVariable(state, kReleased, 0);
            hostWaitResumeNative_.clear();
            writeVariable(state, "PM2_USER_WAIT_COUNT",
                          readVariable(state, "PM2_USER_WAIT_COUNT") + 1);
        };
        // USERWAIT_DEMO is an immediate RET, not an MSCSTP call.
        if (readVariable(state, "USERDEMO") == 55) {
            finish(false);
            return;
        }
        if (!interactive_ || readVariable(state, kHostAck) != 0 ||
            hostWaitResumeNative_ == "WAITU") {
            finish();
            return;
        }
        // MSCSRT samples MUSWRD once before the raw MUSWAT release phase.
        if (readVariable(state, "PM2_SOURCE_MOUSE_CURSOR_ACTIVE") == 0)
            (void)hostInput_.readDelayedMouseButtons();
        const auto& mouse = hostInput_.mouseState();
        if (readVariable(state, kReleased) == 0 &&
            !mouse.leftDown() && !mouse.rightDown()) {
            writeVariable(state, kReleased, 1);
        }
        if (readVariable(state, kReleased) != 0) {
            const auto buttons = hostInput_.readDelayedMouseButtons();
            if (buttons.leftDown || buttons.rightDown) {
                finish();
                return;
            }
        }
        writeVariable(state, "PM2_SOURCE_MOUSE_CURSOR_ACTIVE", 1);
        state.yield = true;
        state.yieldReason = "WAITU user acknowledgement";
        state.repeatOnYield = true;
    });
    nativeApi_.registerFunction("STRLEN", [this](PmBasicAbiState& state) {
        // BBCTOOL.ASM:BBC_STRLEN -> STRINGS.ASM:STRLENSPZ.
        // REG_AX is an address.  Bytes <= 0x20 (including a space) end the
        // count, and the original scan is limited to 256 bytes.
        if (state.callOrigin == PmBasicAbiCallOrigin::Source &&
            state.readGuestByte) {
            state.ax = asm98::strlenspz256(
                static_cast<std::uint16_t>(state.ax), state.readGuestByte);
            return;
        }
        const auto value = state.stringArguments.empty() ?
            readStringVariable(state, "SI") : state.stringArguments.front();
        auto length = std::min<std::size_t>(value.size(), 256U);
        for (std::size_t i = 0; i < length; ++i) {
            if (static_cast<std::uint8_t>(value[i]) <= 0x20U) {
                length = i;
                break;
            }
        }
        state.ax = static_cast<std::int32_t>(length);
    });
    nativeApi_.registerFunction("VALSTR", [](PmBasicAbiState& state) {
        const auto value = asm98::valstr(static_cast<std::uint16_t>(state.ax));
        if (state.writeStringVariable && state.setStringPointer) {
            // VALSTR returns a pointer in SI.  Store the temporary buffer in
            // VM memory first, then point SI at it so SI++/SI+N keeps the
            // source-compatible substring semantics.
            state.writeStringVariable("__PM2_VALSTR", state.callOrigin == PmBasicAbiCallOrigin::Source
                ? asm98::decimalBufferWrites(static_cast<std::uint16_t>(state.ax), asm98::DecimalBufferMode::Compact) : value);
            state.setStringPointer("SI", "__PM2_VALSTR", 0);
            if (state.readVariable) state.si = state.readVariable("SI");
        } else if (state.writeStringVariable) {
            state.writeStringVariable("SI", value);
        }
        state.stringArguments = {value};
    });
    nativeApi_.registerFunction("BORTHDAYSTR", [this](PmBasicAbiState& state) {
        // UNIT_DATE_VAL_TO_STR copies fixed offsets from DECSTR's 5-digit
        // unsigned WORD text, including leading zeros and low-digit truncation.
        // The stable slot models common STR_BUFF: future UNITSTR writers must
        // share it, not allocate a different permanent birthday string.
        const auto bytes = asm98::unitDateValToStr(
            static_cast<std::uint16_t>(state.ax),
            static_cast<std::uint16_t>(state.bx),
            static_cast<std::uint16_t>(state.cx));
        const std::string value(bytes.data(), 10U);
        if (state.callOrigin == PmBasicAbiCallOrigin::Source &&
            state.writeStringVariable) {
            // UNIT_DATE_VAL_TO_STR calls DECSTR for year, month, then day.
            // Its final decimal BUFFER also backs previously returned VALSTR
            // pointers, independently of the date's STR_BUFF result.
            state.writeStringVariable("__PM2_VALSTR", asm98::decimalBufferWrites(
                static_cast<std::uint16_t>(state.cx), asm98::DecimalBufferMode::Raw));
        }
        if (state.writeStringVariable && state.setStringPointer) {
            state.writeStringVariable("__PM2_STR_BUFF", value);
            state.setStringPointer("SI", "__PM2_STR_BUFF", 0);
            if (state.readVariable) state.si = state.readVariable("SI");
        } else {
            writeStringVariable(state, "SI", value);
        }
        state.stringArguments = {value};
    });

    nativeApi_.registerFunction("STRCOPY", [this](PmBasicAbiState& state) {
        if (state.callOrigin == PmBasicAbiCallOrigin::Source &&
            state.readGuestByte && state.writeGuestByte) {
            // BBCTOOL.ASM:711-722. The input is DS:[REG_SI] and the
            // destination DS:[REG_AX]. c_STRLENGTH scans 256 bytes max;
            // REP MOVSB reads *live* guest bytes, including overlap and
            // 16-bit address wrap, then stores exactly one terminating NUL.
            const auto from = static_cast<std::uint16_t>(state.si);
            const auto to = static_cast<std::uint16_t>(state.ax);
            const auto length = asm98::strlength256(from, state.readGuestByte);
            asm98::bbcStrcopy(from, to, length,
                              state.readGuestByte, state.writeGuestByte);
            if (state.refreshGuestStringMirror)
                state.refreshGuestStringMirror(to);
            return;
        }
        if (state.argumentExpressions.empty()) {
            return;
        }
        std::string source;
        std::string destination;
        if (state.argumentExpressions.size() == 1) {
            source = readStringVariable(state, "SI");
            destination = state.argumentExpressions.front();
        } else {
            source = state.stringArguments.empty() ?
                     readStringVariable(state, state.argumentExpressions.front()) :
                     state.stringArguments.front();
            destination = state.argumentExpressions[1];
        }
        // The VM owns pointer arithmetic and writes through C1/C2/... aliases;
        // this native only performs the copy itself.  That keeps FFLNAME,
        // EEWKxx, and name/ending buffers on the same source-compatible path.
        writeStringVariable(state, destination, std::move(source));
    });

    // WIDSCHED.ASM: live bank 2 backing, bank 3 frame/mask/cover,
    // bank 15 calendar digits. Draw into the source write page.
    const auto paintSchedule = [this](PmBasicAbiState& state, int operation) {
        if (logicOnlyRasterSkipForTesting_ && !interactive_) return;
        const auto a=state.ax,b=state.bx,c=state.cx,d=state.dx,si=state.si;
        const auto oldVirtual=patternDrawTarget_;
        patternDrawTarget_=false;
        auto paint=[&](int bank,int record,int x,int y,bool mask=false){
            selectedPatternBank_=bank; state.ax=x;state.bx=y;state.cx=record;
            writeVariable(state,"PM2_PICTUER_NUM",record); // PT_SCHED_* / PUT_NUMBER
            blitPattern(state,mask,false,0);
        };
        auto& target=video_.legacyWritePage();
        const auto digits=[&](int value,int length,int x,int y){
            const auto text=std::to_string(value);
            for(int dy=0;dy<16;++dy)for(int dx=0;dx<length*8;++dx){
                auto at=(y+dy)*640+x*8+dx;target.indexedPixels.at(at)=0;target.alpha.at(at)=255;
            }
            for(int i=0;i<length;++i){int n=i+(int)text.size()-length;
                if(n>=0&&text[n]>='0'&&text[n]<='9')paint(15,30+text[n]-'0',x+i,y);
            }
        };
        bool ready=true;
        if(operation==0){
            selectedPatternBank_=2;clearPattern(state);int slot=-1;
            ready=captureWindowBankRect(state,2,1,8,30,240,slot);
            if(ready){selectedPatternBank_=3;
                ready=loadGeneratedPattern(state,"FXSCHD.PT1",false)&&
                    loadGeneratedPattern(state,"FXSCMSK.PT1",true)&&
                    loadGeneratedPattern(state,"FXSCDAY.PT1",true)&&ensureRpgCalendarBank(state);
            }
            if(ready){paint(3,0,1,8);digits(si,4,10,16);if(d>=1&&d<=12)paint(15,10+d,16,16);}
        }
        if(operation==2){selectedPatternBank_=2;putLiveBackupSlot(state,2,0);}
        if(operation!=2&&ready){
            const int start=readVariable(state,"PM2_SCHD_START_DAY"),week=readVariable(state,"PM2_SCHD_START_WEEK"),end=readVariable(state,"PM2_SCHD_END_DAY");
            const int first=operation==0?start:a,last=operation==0?end:b,icon=operation==0?-1:c;
            if(first>=start&&last<=end&&last>=first){
                for(int day=first;day<=last;++day){
                    const int n=day-start+week,x=2+(n%7)*4,y=48+(n/7)*32;
                    if(icon==-1)paint(3,3,x,y);
                    else if(pc98VisualCatalog_){auto part=pc98VisualCatalog_->itemIcon(icon);if(part.image)(void)Pc98VideoGraph::rasterizeIcon(target,*part.image,x,y,state.sourceScript,state.sourceLine);}
                    paint(3,1,x,y,true);
                    if(day<10)paint(15,50+day,x+2,y+14);
                    else digits(day,2,x+2,y+14);
                }
            }
        }
        selectedPatternBank_=0;target.selectedBank=0;
        patternDrawTarget_=oldVirtual;
        state.ax=a;state.bx=b;state.cx=c;state.dx=d;state.si=si;
    };
    nativeApi_.registerFunction("SCHD_OPEN", [this,paintSchedule](PmBasicAbiState& state) {
        const auto start = std::clamp<std::int32_t>(state.ax, 1, 31);
        const auto startWeek = std::clamp<std::int32_t>(state.bx, 0, 6);
        const auto end = std::clamp<std::int32_t>(state.cx, start, 31);
        writeVariable(state, "PM2_SCHD_ACTIVE", 1);
        writeVariable(state, "PM2_SCHD_START_DAY", start);
        writeVariable(state, "PM2_SCHD_START_WEEK", startWeek);
        writeVariable(state, "PM2_SCHD_END_DAY", end);
        writeVariable(state, "PM2_SCHD_MONTH", state.dx);
        writeVariable(state, "PM2_SCHD_YEAR", state.si);
        writeVariable(state, "PM2_SCHD_ICON_COUNT", 0);
        auto scheduleCount = 1;
        auto scheduleStart = start;
        for (std::int32_t index = 0; index < 3; ++index) {
            writeVariable(state, "SCH_STARTDAY[" + std::to_string(index) + "]",
                          scheduleStart);
            if (scheduleStart + 12 >= end) {
                writeVariable(state, "SCH_ENDDAY[" + std::to_string(index) + "]", end);
                break;
            }
            writeVariable(state, "SCH_ENDDAY[" + std::to_string(index) + "]",
                          scheduleStart + 9);
            scheduleStart += 10;
            scheduleCount = index + 2;
        }
        writeVariable(state, "SCH_COUNT", scheduleCount);
        paintSchedule(state,0);
    });
    nativeApi_.registerFunction("SCHD_CLOSE", [this,paintSchedule](PmBasicAbiState& state) {
        paintSchedule(state,2);
        writeVariable(state, "PM2_SCHD_ACTIVE", 0);
        writeVariable(state, "PM2_SCHD_ICON_COUNT", 0);
    });
    nativeApi_.registerFunction("SCHD_ICON", [this,paintSchedule](PmBasicAbiState& state) {
        if (readVariable(state, "PM2_SCHD_ACTIVE") == 0) {
            throw Error("SCHD_ICON called without active SCHD_OPEN presentation");
        }
        // WIDSCHD_SET_ICON rejects AX > BX and a span greater than 32,
        // using unsigned WORD arithmetic. Never turn a reversed range into
        // a valid one-day edit. Keep the host safety bound on calendar dates.
        const auto first = static_cast<std::uint16_t>(state.ax);
        const auto last = static_cast<std::uint16_t>(state.bx);
        if (first > last || static_cast<unsigned>(last) - first + 1U > 32U ||
            first < readVariable(state, "PM2_SCHD_START_DAY") ||
            last > readVariable(state, "PM2_SCHD_END_DAY")) return;
        const auto count = std::clamp(readVariable(state, "PM2_SCHD_ICON_COUNT"), 0, 63);
        const auto suffix = '[' + std::to_string(count) + ']';
        writeVariable(state, "PM2_SCHD_ICON_FIRST" + suffix, first);
        writeVariable(state, "PM2_SCHD_ICON_LAST" + suffix, last);
        writeVariable(state, "PM2_SCHD_ICON_ID" + suffix, state.cx);
        writeVariable(state, "PM2_SCHD_ICON_COUNT", count + 1);
        paintSchedule(state,1);
    });
    nativeApi_.registerFunction("ITEMPRN", [this](PmBasicAbiState& state) {
        const auto function = static_cast<std::uint8_t>(state.ax);
        // BBCTOOL3 ITEMPRN compares AL; unknown selectors simply RET.
        if (function < 1 || function > 6) return;
        item_.operation = function;
        item_.sourceScript = state.sourceScript;
        item_.sourceLine = state.sourceLine;

        const auto key = [](int table, int index) {
            return std::string("ITEMID_TBL") + std::to_string(table) + '[' +
                   std::to_string(index) + ']';
        };
        const auto refresh = [this, &state, &key]() {
            item_.entries.clear();
            item_.count = std::clamp(readVariable(state, "ITEMID_CNT"), 0, 256);
            if (item_.type != 5 || item_.count <= 0) {
                item_.page = 0; item_.pageCount = 0; item_.selected = -1;
                if (item_.count <= 0) item_.active = false;
                return;
            }
            item_.pageCount = item_.count;
            item_.page = item_.pageEnabled
                             ? std::clamp(readVariable(state, "PAGE_CURRENT"), 0,
                                          std::max(0, item_.pageCount - 1))
                             : 0;
            item_.selected = readVariable(state, "ISITM");
            if (item_.selected < -1 || item_.selected >= item_.count) item_.selected=-1;
            const int sourceIndex=item_.page;
            RetailItemEntry entry;
            entry.sourceIndex=sourceIndex;
            entry.name=readStringVariable(state,key(1,sourceIndex));
            entry.icon=readVariable(state,key(2,sourceIndex));
            entry.gold=readVariable(state,key(3,sourceIndex));
            entry.help=readStringVariable(state,key(4,sourceIndex));
            entry.value1=readVariable(state,key(5,sourceIndex));
            entry.text2=readStringVariable(state,key(6,sourceIndex));
            entry.value2=readVariable(state,key(7,sourceIndex));
            entry.selected=sourceIndex==item_.selected;
            item_.entries.push_back(std::move(entry));
        };
        const auto publish = [this, &state]() {
            writeVariable(state,"PM2_ITEM_ACTIVE",item_.active?1:0);
            writeVariable(state,"PM2_ITEM_FUNCTION",item_.operation);
            writeVariable(state,"PM2_ITEM_TYPE",item_.type);
            writeVariable(state,"PM2_ITEM_X",item_.xBytes);
            writeVariable(state,"PM2_ITEM_Y",item_.y);
            writeVariable(state,"PM2_ITEM_WIDTH",item_.widthBytes);
            writeVariable(state,"PM2_ITEM_HEIGHT",item_.height);
            writeVariable(state,"PM2_ITEM_COUNT",item_.count);
            writeVariable(state,"PM2_ITEM_PAGE",item_.page);
            writeVariable(state,"PM2_ITEM_PAGE_COUNT",item_.pageCount);
            writeVariable(state,"PM2_ITEM_CANCEL",item_.cancelEnabled?1:0);
            writeVariable(state,"PM2_ITEM_FUNCTION_ENABLED",item_.functionEnabled?1:0);
            writeVariable(state,"PM2_ITEM_PAGE_ENABLED",item_.pageEnabled?1:0);
            writeVariable(state,"PM2_ITEM_SELECTED",item_.selected);
            // PAGE_CURRENT is source-owned. Only WIDMULTCURONOFF (6) resets
            // it, and PAGE_SET normalizes it at the next open.
        };

        switch (function) {
        case 1: // WIDMULT3OPEN. Retail PC-98 callsites use type 5.
            if (state.bx != 5) {
                throw Error("ITEMPRN open type is outside verified retail type 5");
            }
            item_.type=5; item_.widthBytes=19; item_.height=62; item_.active=true;
            refresh();
            writeVariable(state, "PAGE_CURRENT", item_.page);
            if (item_.count > 0) { captureWIDMULTBackups(state, 5, item_.count); drawWIDMULTPage(state, 5, item_.count, false); }
            break;
        case 2: // WIDMULT3CLOSE
            restoreWIDMULTBackups(state);
            item_.active=false; item_.entries.clear(); item_.selected=-1;
            break;
        case 3: // WIDMULTTP5XY, byte-column / scanline coordinates
            // WIDMULTTP5XY sets the origin for the next open only.
            item_.xBytes=std::clamp(state.bx,0,80);
            item_.y=std::clamp(state.cx,0,400);
            break;
        case 4: // cancel control
            item_.cancelEnabled=state.bx!=0;
            break;
        case 5: // function/help control
            item_.functionEnabled=state.bx!=0;
            break;
        case 6: // page cursor control
            item_.pageEnabled=state.bx!=0;
            // WIDMULTCURONOFF stores the input WORD, not normalized bool.
            writeVariable(state, "FLAG_PAGECUR_EN", state.bx);
            item_.page=0;
            writeVariable(state, "PAGE_CURRENT", 0);
            if(item_.active) refresh();
            break;
        default:
            throw Error("ITEMPRN function is outside supported source dispatch");
        }
        publish();
    });

    // WIDMULT LOC_05BRINK: OFF six V-SYNCs, ON six V-SYNCs, repeat
    // twice, then OFF and return the original selected record.
    const auto selectorBlink=[this](PmBasicAbiState& state, int type, int count,
                                   std::optional<int>& selection) {
        int phase=readVariable(state,"PM2_WIDMULT_BLINK_PHASE");
        if(phase==0){
            if(!selection)return false;
            const bool armed=readVariable(state,"PM2_WIDMULT_ARM")!=0;
            writeVariable(state,"PM2_WIDMULT_ARM",0);
            const int capacity=type==1?12:type==4?10:16;
            const int base=readVariable(state,"PAGE_CURRENT")*capacity;
            if(!armed||!interactive_||*selection<base||*selection>=std::min(count,base+capacity))return false;
            writeVariable(state,"PM2_WIDMULT_BLINK_SELECTION",*selection);
            setItemSelectorFocus(*selection);
            setItemSelectorFocus(-1);
            phase=1;
        }else{
            selection=readVariable(state,"PM2_WIDMULT_BLINK_SELECTION");
            if(readVariable(state,"PM2_VSYNC_MAIN_REMAINING")>0){
                state.yield=true;state.repeatOnYield=true;state.yieldReason="WIDMULT selection V-SYNC wait";return true;
            }
            hostWaitResumeNative_.clear();
            ++phase;
            if(phase>4){setItemSelectorFocus(-1);writeVariable(state,"PM2_WIDMULT_BLINK_PHASE",0);return false;}
            setItemSelectorFocus(phase%2==0?*selection:-1);
        }
        writeVariable(state,"PM2_WIDMULT_BLINK_PHASE",phase);
        writeVariable(state,"PM2_VSYNC_MAIN_REMAINING",6);
        writeVariable(state,"PM2_VSYNC_MAIN_ACTIVE",1);
        state.yield=true;state.repeatOnYield=true;state.yieldReason="WIDMULT selection V-SYNC wait";
        return true;
    };
    nativeApi_.registerFunction("ITEMSLCT", [this,selectorBlink](PmBasicAbiState& state) {
        // ITEMSLCT is the WIDMULT-backed selector used by the local
        // SCHD_IT_SLCT helper.  It returns an index through ISITM; leaving
        // this as a no-op fallback silently forced every schedule/activity
        // list to its first entry.  ITEMPRN is presentation-only, so mirror
        // the selected record into its snapshot without making that snapshot
        // the canonical gameplay owner.
        const auto count = std::max<std::int32_t>(0,
                                                  readVariable(state, "ITEMID_CNT"));
        const int widmultType = state.ax >= 1 && state.ax <= 4
                                    ? state.ax
                                    : item_.type >= 1 && item_.type <= 4
                                          ? item_.type : 0;
        if (readVariable(state, "PM2_WIDMULT_PENDING") != 1 && count > 0 && widmultType > 0) {
            const int capacity = widmultType == 1 ? 12 : widmultType == 4 ? 10 : 16;
            const int pages = (count + capacity - 1) / capacity;
            const int page = readVariable(state, "PAGE_CURRENT");
            if (!item_.pageEnabled || page < 0 || page >= pages) writeVariable(state, "PAGE_CURRENT", 0);
            item_.page = readVariable(state, "PAGE_CURRENT");
            captureWIDMULTBackups(state, widmultType, count);
            drawWIDMULTPage(state, widmultType, count);
            writeVariable(state, "PM2_WIDMULT_PENDING", 1);
            writeVariable(state,"PM2_WIDMULT_FOCUS",-1);
            writeVariable(state,"PM2_WIDMULT_GROUPS_VALID",0);
            writeVariable(state,"PM2_WIDMULT_POINTER_MODE",0);
        }
        const auto setSelection = [this, &state](std::int32_t selected) {
            setItemSelectorFocus(-1);
            restoreWIDMULTBackups(state);
            writeVariable(state, "PM2_WIDMULT_PENDING", 0);
            writeVariable(state, "ISITM", selected);
            item_.selected = selected;
            writeVariable(state, "PM2_ITEM_SELECTED", selected);
            for (auto& entry : item_.entries) {
                entry.selected = entry.sourceIndex == selected;
            }
        };
        if (count == 0) {
            setSelection(-1);
            return;
        }
        if (readVariable(state, "WIDMDEMO") == 55 &&
            widmultType >= 1 && widmultType <= 4) {
            // WIDMULT.ASM::WIDMAIN_DEMO waits, then calls RANDAM with the
            // current page's visible item count plus its escape slot.
            const auto waitTicks = std::max<std::int32_t>(
                0, readVariable(state, "WIDMDEMOWAIT"));
            if (interactive_ && waitTicks > 0) {
                if (hostWaitResumeNative_ == "ITEMSLCT") {
                    if (readVariable(state, "PM2_VSYNC_MAIN_REMAINING") > 0) {
                        state.yield = true;
                        state.yieldReason = "ITEMSLCT demo V-SYNC wait";
                        state.repeatOnYield = true;
                        return;
                    }
                    hostWaitResumeNative_.clear();
                } else {
                    writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", waitTicks);
                    writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 1);
                    state.yield = true;
                    state.yieldReason = "ITEMSLCT demo V-SYNC wait";
                    state.repeatOnYield = true;
                    return;
                }
            }
            writeVariable(state, "PM2_VSYNC_MAIN_REMAINING", 0);
            writeVariable(state, "PM2_VSYNC_MAIN_ACTIVE", 0);
            writeVariable(state, "PM2_WIDMULT_DEMO_WAIT_COUNT",
                          readVariable(state, "PM2_WIDMULT_DEMO_WAIT_COUNT") + 1);
            writeVariable(state, "PM2_WIDMULT_DEMO_WAIT_TICKS",
                          readVariable(state, "PM2_WIDMULT_DEMO_WAIT_TICKS") +
                              waitTicks);
            static constexpr std::array<std::int32_t, 4> visiblePerPage{
                12, 16, 16, 10,
            };
            const auto pageSize = visiblePerPage[
                static_cast<std::size_t>(widmultType - 1)];
            const auto pageCount = (count + pageSize - 1) / pageSize;
            const auto page = readVariable(state, "FLAG_PAGECUR_EN") != 0
                ? std::clamp(readVariable(state, "PAGE_CURRENT"), 0,
                             std::max(0, pageCount - 1))
                : 0;
            const auto pageBase = page * pageSize;
            const auto visibleCount = std::clamp(count - pageBase, 0, pageSize);
            const auto maximum = visibleCount + 1;
            auto random = std::int32_t{1};
            if (maximum > 1) {
                const auto bucket = 20000 / maximum;
                random = ((nextRandomSample() - 1) * 100) / bucket + 1;
                if (random > maximum) random = maximum;
            }
            auto selected = random - 1;
            if (selected == visibleCount) {
                selected = -1;
            } else {
                selected += pageBase;
            }
            setSelection(selected);
            return;
        }
        std::optional<int> selected;
        if(readVariable(state,"PM2_WIDMULT_BLINK_PHASE")==0){
            if(!dialogSelections_.empty()){selected=dialogSelections_.front();dialogSelections_.pop_front();}
            else if(dialogSelection_){selected=*dialogSelection_;dialogSelection_.reset();}
        }
        if(selectorBlink(state,widmultType,count,selected))return;
        if(selected){
            const bool extension=item_.functionEnabled&&(*selected==-2||*selected==-3);
            const int capacity=widmultType==1?12:widmultType==4?10:16;
            const int base=readVariable(state,"PAGE_CURRENT")*capacity;
            if(!extension&&(*selected<base||*selected>=std::min(count,base+capacity)))*selected=-1;
            setSelection(*selected);return;
        }
        if (!interactive_) {
            const int capacity=widmultType==1?12:widmultType==4?10:16;
            setSelection(readVariable(state,"PAGE_CURRENT")*capacity);
            return;
        }
        // WIDMAIN is still waiting: do not close or recapture on resume.
        state.yield = true;
        state.yieldReason = "ITEMSLCT item selection";
        state.repeatOnYield = true;
    });

    const auto itemKey = [](const char* base, std::int32_t record) {
        return std::string(base) + '[' + std::to_string(record) + ']';
    };
    const auto itemCount = [this](const PmBasicAbiState& state) {
        return std::max<std::int32_t>(0, readVariable(state, "ITEM_MAX"));
    };
    const auto itemAttribute = [this, itemKey](const PmBasicAbiState& state,
                                                std::int32_t record) {
        const auto raw = static_cast<std::uint16_t>(readVariable(state, itemKey("ITEM_ATTR", record)));
        if (raw < 1000) return std::pair<std::int32_t, std::int32_t>{0, raw};
        if (raw < 2000) return std::pair<std::int32_t, std::int32_t>{1, raw - 1000};
        if (raw < 3000) return std::pair<std::int32_t, std::int32_t>{2, raw - 2000};
        if (raw < 4000) return std::pair<std::int32_t, std::int32_t>{3, raw - 3000};
        if (raw < 5000) return std::pair<std::int32_t, std::int32_t>{4, raw - 4000};
        if (raw < 6000) return std::pair<std::int32_t, std::int32_t>{5, raw - 5000};
        // GET_ATTR falls through to category zero for WORDs >= 6000.
        return std::pair<std::int32_t, std::int32_t>{0, raw};
    };

    // PARAEDIT.ASM's ITM_PROG_UP/DOWN interprets the compact item program
    // stored in ITEM_PROG.  These strings are deliberately not executed by
    // recursively entering the PM-BASIC VM: the source parser treats them as
    // a tiny, separate stat-program language (SYMBOL [+|-|=] value and
    // SYMBOL!), and FAR_PROG_CHECK applies each operation directly to the
    // process-wide symbol table.  Keep that boundary explicit and preserve
    // the source's reverse-mode rules for equipment removal.
    struct ItemProgramResult {
        int status = 0;
        std::optional<std::int32_t> lastValue;
    };
    const auto applyItemProgram = [this](PmBasicAbiState& state,
                                         const std::string& program,
                                         bool reverse) {
        // PARAEDIT PROG_CHECK uses BBSTRSYMBGET, SKIP_SPC and STRDEC.
        // It accepts spaces around operators. Arithmetic addresses WORDs.
        writeVariable(state, "PM2_ITEM_PROGRAM_ERROR", 0);
        ItemProgramResult result;
        std::size_t pos = 0;
        const auto peek = [&]() -> char {
            return pos < program.size() ? program[pos] : '\0';
        };
        const auto skip = [&]() {
            while (peek() == ' ' || peek() == '\t') ++pos;
        };
        const auto symbolChar = [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') || c == '_' || c == '$';
        };
        const auto symbol = [&](std::size_t limit) {
            const auto start = pos;
            if (peek() == '+' || peek() == '-') ++pos;
            while (pos - start < limit && symbolChar(peek())) ++pos;
            return program.substr(start, pos - start);
        };
        const auto fail = [&]() {
            result.status = 1;
            writeVariable(state, "PM2_ITEM_PROGRAM_ERROR", 1);
            writeVariable(state, "FLAGERROR", 127); // FAR_PROG_CHECK_ERROR
        };
        while (true) {
            skip();
            if (peek() == '\0') break;
            // PARAEDIT PROG_CHECK calls BBSTRSYMBGET directly (no c_STRCAPS).
            const auto name = symbol(static_cast<std::uint16_t>(readVariable(state, "STRSYMMAX")));
            const auto symbolAddress = static_cast<std::uint16_t>(readVariable(state, "STRSYMBOL"));
            if (!state.writeGuestByte || name.size() >= kPc98SymbolScratchCapacity ||
                static_cast<std::size_t>(symbolAddress) + name.size() + 1 > PmBasicGuestMemory::kByteSize)
                throw Error("item PROG_CHECK: symbol scratch outside virtual aperture");
            for (std::size_t i = 0; i <= name.size(); ++i)
                state.writeGuestByte(static_cast<std::uint16_t>(symbolAddress + i),
                    i == name.size() ? 0 : static_cast<std::uint8_t>(name[i]));
            writeVariable(state, "STRSYMLEN", static_cast<std::int32_t>(name.size()));
            if (!asm98::isSourceDataSymbol(name) || !runtime_.guestMemory().containsSymbol(name)) {
                fail();
                break;
            }
            skip();
            const auto operation = peek();
            // PROG_CHECK calls VALUE_GET before dispatching OPERA, even for !
            // or an invalid operator. VALUE_GET's BBSTRSYMBGET writes through
            // NUL into the shared STR_BUFF, without clearing the remaining bytes.
            if (operation != '\0') ++pos;
            skip();
            const auto valueText = symbol(255); // VALUE_GET -> c_STRDEC
            if (!state.writeGuestByte) throw Error("item VALUE_GET: guest DATA unavailable");
            for (std::size_t i = 0; i <= valueText.size(); ++i) {
                state.writeGuestByte(static_cast<std::uint16_t>(kPc98SharedStrBufferAddress + i),
                    i == valueText.size() ? 0 : static_cast<std::uint8_t>(valueText[i]));
            }
            if (state.refreshGuestStringMirror) state.refreshGuestStringMirror(kPc98SharedStrBufferAddress);
            std::uint16_t magnitude = 0;
            std::size_t valuePos = 0;
            const bool negative = !valueText.empty() && valueText[0] == '-';
            if (!valueText.empty() && (valueText[0] == '+' || negative)) ++valuePos;
            while (valuePos < valueText.size() && valueText[valuePos] >= '0' && valueText[valuePos] <= '9') {
                magnitude = static_cast<std::uint16_t>(magnitude * 10U + (valueText[valuePos++] - '0'));
            }
            if (negative) magnitude = static_cast<std::uint16_t>(0U - magnitude);
            result.lastValue = static_cast<std::int16_t>(magnitude);
            if (operation != '!' && operation != '+' && operation != '-' && operation != '=') {
                fail();
                break;
            }
            const auto current = static_cast<std::uint16_t>(readVariable(state, name));
            std::uint16_t next = current;
            if (operation == '!') next = reverse ? 0 : 1;
            else if (operation == '=') next = magnitude;
            else if ((operation == '+') != reverse)
                next = static_cast<std::uint16_t>(current + magnitude); // ADD WORD
            else
                next = current < magnitude ? 0 : static_cast<std::uint16_t>(current - magnitude); // SUB/JNB
            writeVariable(state, name, static_cast<std::int16_t>(next));
        }
        return result;
    };

    const auto readItemProgram = [this](const PmBasicAbiState& state, const std::string& field) {
        const auto address = static_cast<std::uint16_t>(readVariable(state, field));
        // PARAEDIT reads the NUL-terminated program through DS:SI even if
        // the pointer is not a registered C-string buffer. Do not resolve it
        // by field name or truncate at the declared item-record size.
        return runtime_.guestMemory().readCString(address);
    };
    const auto itemFieldLength = [this](const PmBasicAbiState& state, const char* field) {
        return static_cast<std::uint16_t>(readVariable(state, field));
    };

    const auto clearEquippedCategory = [this, itemKey, itemCount](
                                            PmBasicAbiState& state,
                                            std::int32_t category) {
        const auto count = itemCount(state);
        if (category < 0 || category > 3) return;
        for (std::int32_t index = 0; index < count; ++index) {
            const auto raw = static_cast<std::uint16_t>(
                readVariable(state, itemKey("ITEM_ATTR", index)));
            if (raw < category * 1000 || raw >= (category + 1) * 1000) continue;
            writeVariable(state, itemKey("ITEM_ATTR", index), raw & ~1);
        }
    };
    // PARAEDIT STR_COPY -> STRSETZ copies through NUL without padding.
    // STR_FILL is a different operation, clearing the entire field.
    const auto copyItemField = [this](PmBasicAbiState& state,
                                      const std::string& destination,
                                      std::uint16_t source, std::uint16_t capacity) {
        if (!state.readGuestByte || !state.writeGuestByte)
            throw Error("item STR_COPY: guest DATA unavailable");
        const auto target = static_cast<std::uint16_t>(readVariable(state, destination));
        for (std::uint16_t i = 0; i < capacity; ++i) {
            const auto value = state.readGuestByte(static_cast<std::uint16_t>(source + i));
            state.writeGuestByte(static_cast<std::uint16_t>(target + i), value);
            if (value == 0) break;
        }
        if (state.refreshGuestStringMirror) state.refreshGuestStringMirror(target);
    };
    const auto clearItemField = [this](PmBasicAbiState& state,
                                       const std::string& destination,
                                       std::uint16_t capacity) {
        if (!state.writeGuestByte) throw Error("item STR_FILL: guest DATA unavailable");
        const auto target = static_cast<std::uint16_t>(readVariable(state, destination));
        for (std::uint16_t i = 0; i < capacity; ++i)
            state.writeGuestByte(static_cast<std::uint16_t>(target + i), 0);
        if (state.refreshGuestStringMirror) state.refreshGuestStringMirror(target);
    };
    const auto equipmentOwnerPrefix = [](std::int32_t category) {
        switch (category) {
        case 1: return std::string("EQUIP");
        case 2: return std::string("ARMS");
        case 3: return std::string("DRESS");
        default: return std::string{};
        }
    };
    const auto clearEquipmentOwner = [this, equipmentOwnerPrefix,
                                      applyItemProgram, clearItemField, readItemProgram, itemFieldLength](
                                         PmBasicAbiState& state,
                                         std::int32_t category) {
        const auto prefix = equipmentOwnerPrefix(category);
        if (prefix.empty()) return ItemProgramResult{};

        // SOUBI_CLEAR/CHANGE use the current owner record's copied program as
        // the authoritative value to reverse before clearing or replacing it.
        const auto result = applyItemProgram(state,
                         readItemProgram(state, prefix + "_PROG"), true);
        writeVariable(state, prefix + "_ICON", 0);
        writeVariable(state, prefix + "_GOLD", 0);
        clearItemField(state, prefix + "_NAME", itemFieldLength(state, "ITEM_NAME_LEN"));
        clearItemField(state, prefix + "_PROG", itemFieldLength(state, "ITEM_PROG_LEN"));
        clearItemField(state, prefix + "_HELP", itemFieldLength(state, "ITEM_HELP_LEN"));
        if (category == 3) writeVariable(state, "DRESS_NUM", 0);
        return result;
    };
    const auto installEquipmentOwner = [this, itemKey, equipmentOwnerPrefix,
                                        applyItemProgram, copyItemField, readItemProgram, itemFieldLength](
                                           PmBasicAbiState& state,
                                           std::int32_t category,
                                           std::int32_t record) {
        const auto prefix = equipmentOwnerPrefix(category);
        if (prefix.empty()) return ItemProgramResult{};

        // SOUBI_CHANGE reverses the old program without clearing its bytes.
        const auto previous = applyItemProgram(state, readItemProgram(state, prefix + "_PROG"), true);
        writeVariable(state, prefix + "_ICON",
                      readVariable(state, itemKey("ITEM_ICON", record)));
        writeVariable(state, prefix + "_GOLD",
                      readVariable(state, itemKey("ITEM_GOLD", record)));
        copyItemField(state, prefix + "_NAME", static_cast<std::uint16_t>(readVariable(state, itemKey("ITEM_NAME", record))), itemFieldLength(state, "ITEM_NAME_LEN"));
        copyItemField(state, prefix + "_PROG", static_cast<std::uint16_t>(readVariable(state, itemKey("ITEM_PROG", record))), itemFieldLength(state, "ITEM_PROG_LEN"));
        copyItemField(state, prefix + "_HELP", static_cast<std::uint16_t>(readVariable(state, itemKey("ITEM_HELP", record))), itemFieldLength(state, "ITEM_HELP_LEN"));
        auto result = applyItemProgram(state,
                         readItemProgram(state, prefix + "_PROG"), false);
        if (!result.lastValue) result.lastValue = previous.lastValue;
        if (category == 3) {
            writeVariable(state, "DRESS_NUM",
                          readVariable(state, prefix + "_ICON") - 42);
        }
        return result;
    };

    nativeApi_.registerFunction("ITEM_INST", [this, itemKey, itemCount,
                                                itemAttribute, applyItemProgram, copyItemField, readItemProgram, itemFieldLength](PmBasicAbiState& state) {
        const auto count = itemCount(state);
        const auto dimension = std::max<std::int32_t>(
            0, readVariable(state, "ITEM_DIM"));
        if (count >= dimension) {
            state.ax = 1;
            return;
        }
        writeVariable(state, itemKey("ITEM_ICON", count), state.bx);
        writeVariable(state, itemKey("ITEM_GOLD", count), state.cx);
        writeVariable(state, itemKey("ITEM_ATTR", count), state.dx);
        copyItemField(state, itemKey("ITEM_NAME", count), static_cast<std::uint16_t>(state.si), itemFieldLength(state, "ITEM_NAME_LEN"));
        copyItemField(state, itemKey("ITEM_PROG", count), static_cast<std::uint16_t>(state.di), itemFieldLength(state, "ITEM_PROG_LEN"));
        copyItemField(state, itemKey("ITEM_HELP", count), static_cast<std::uint16_t>(state.bp), itemFieldLength(state, "ITEM_HELP_LEN"));
        writeVariable(state, "ITEM_MAX", count + 1);
        const auto [category, ignored] = itemAttribute(state, count);
        if (category == 4) {
            applyItemProgram(state, readItemProgram(state, itemKey("ITEM_PROG", count)), false);
        }
        state.ax = 0;
    });
    nativeApi_.registerFunction("ITEM_KILL", [this, itemKey, itemCount,
                                                itemAttribute, applyItemProgram, readItemProgram, itemFieldLength](
                                                   PmBasicAbiState& state) {
        const auto count = itemCount(state);
        const auto record = state.ax;
        if (record < 0 || record >= count) return;
        const auto [category, ignored] = itemAttribute(state, record);
        const auto itemProgram = readItemProgram(state, itemKey("ITEM_PROG", record));
        // PARA_ITEM_KILL reverses permanent up-parameter items, while the
        // source's up-once category intentionally runs its program once at
        // removal. This is unusual but is the documented ITM_PROG_DOWN / UP
        // dispatch in PARAEDIT.ASM.
        if (category == 4) {
            applyItemProgram(state, itemProgram, true);
        } else if (category == 5) {
            applyItemProgram(state, itemProgram, false);
        }
        const auto tail = count - 1;
        writeVariable(state, "ITEM_MAX", tail);
        if (record == tail) {
            // PARA_ITEM_KILL branches to its exit when no records follow the
            // deleted entry. That source path intentionally skips
            // ITEM_CLEANER and leaves the unused record bytes untouched.
            return;
        }

        // PARA_ITEM_KILL shifts every record after the deleted one down, then
        // ITEM_CLEANER clears every unused slot through ITEM_DIM (not just the
        // newly exposed tail record).
        for (auto index = record; index + 1 < count; ++index) {
            writeVariable(state, itemKey("ITEM_ICON", index),
                          readVariable(state, itemKey("ITEM_ICON", index + 1)));
            writeVariable(state, itemKey("ITEM_GOLD", index),
                          readVariable(state, itemKey("ITEM_GOLD", index + 1)));
            writeVariable(state, itemKey("ITEM_ATTR", index),
                          readVariable(state, itemKey("ITEM_ATTR", index + 1)));
        }
        // REP MOVSB moves complete records, including bytes after NUL.
        for (const auto* field : {"ITEM_NAME", "ITEM_PROG", "ITEM_HELP"}) {
            const auto target = static_cast<std::uint16_t>(readVariable(state, itemKey(field, record)));
            const auto source = static_cast<std::uint16_t>(readVariable(state, itemKey(field, record + 1)));
            const auto stride = static_cast<std::uint16_t>(source - target);
            const auto length = static_cast<std::uint16_t>(static_cast<std::uint32_t>(stride) * (tail - record));
            for (std::uint32_t i = 0; i < length; ++i)
                state.writeGuestByte(static_cast<std::uint16_t>(target + i),
                                     state.readGuestByte(static_cast<std::uint16_t>(source + i)));
            if (state.refreshGuestStringMirror)
                for (auto index = record; index < tail; ++index)
                    state.refreshGuestStringMirror(static_cast<std::uint16_t>(readVariable(state, itemKey(field, index))));
        }
        const auto dimension = std::max<std::int32_t>(
            0, readVariable(state, "ITEM_DIM"));
        for (auto unused = tail; unused < dimension; ++unused) {
            writeVariable(state, itemKey("ITEM_ICON", unused), 0);
            writeVariable(state, itemKey("ITEM_GOLD", unused), 0);
            writeVariable(state, itemKey("ITEM_ATTR", unused), 0);
        }
        // STRING_AREA_FILL clears a contiguous range based on the first
        // pointer and the live WORD length, not per-slot pointer dereferences.
        for (const auto& [field, lengthSymbol] : {
                 std::pair{"ITEM_NAME", "ITEM_NAME_LEN"},
                 std::pair{"ITEM_PROG", "ITEM_PROG_LEN"},
                 std::pair{"ITEM_HELP", "ITEM_HELP_LEN"}}) {
            const auto length = itemFieldLength(state, lengthSymbol);
            const auto base = static_cast<std::uint16_t>(readVariable(state, itemKey(field, 0)));
            const auto first = static_cast<std::uint16_t>(base + static_cast<std::uint32_t>(length) * tail);
            const auto bytes = static_cast<std::uint16_t>(static_cast<std::uint32_t>(length) * (dimension - tail));
            for (std::uint32_t i = 0; i < bytes; ++i)
                state.writeGuestByte(static_cast<std::uint16_t>(first + i), 0);
            if (state.refreshGuestStringMirror)
                for (auto unused = tail; unused < dimension; ++unused)
                    state.refreshGuestStringMirror(static_cast<std::uint16_t>(readVariable(state, itemKey(field, unused))));
        }
    });
    nativeApi_.registerFunction("ITEM_SRCH", [this, itemKey, itemCount,
                                                itemAttribute, clearEquippedCategory,
                                                clearEquipmentOwner,
                                                installEquipmentOwner](PmBasicAbiState& state) {
        const auto count = itemCount(state);
        switch (static_cast<std::uint8_t>(state.ax)) {
        case 1:
        case 2: {
            // ICON_SRCH_SRCH stores BX into ITM_NUM on EVERY search, including
            // continuation. The saved scan range changes only on success
            // (first search initializes it before scanning).
            const auto function = static_cast<std::uint16_t>(state.ax);
            const auto icon = static_cast<std::uint16_t>(state.bx);
            writeVariable(state, "ITM_NUM", state.bx);
            if (count > 0 && (function == 1 || function == 2)) {
                if (function == 1) {
                    iconSearchNext_ = 0;
                    writeVariable(state, "PM2_ICON_SCH_COUNT", count);
                }
                const auto remaining = readVariable(state, "PM2_ICON_SCH_COUNT");
                const auto dimension = readVariable(state, "ITEM_DIM");
                for (std::int32_t offset = 0; offset < remaining; ++offset) {
                    const auto record = iconSearchNext_ + offset;
                    // Bound corrupt scans to the modeled source table.
                    if (record < 0 || record >= dimension) break;
                    if (static_cast<std::uint16_t>(readVariable(state, itemKey("ITEM_ICON", record))) == icon) {
                        iconSearchNext_ = record + 1;
                        const auto left = remaining - offset - 1;
                        writeVariable(state, "PM2_ICON_SCH_COUNT", left);
                        state.dx = static_cast<std::int16_t>(static_cast<std::uint16_t>(count - left - 1));
                        state.ax = 1;
                        return;
                    }
                }
            }
            state.ax = 0;
            state.dx = 0;
            return;
        }
        case 3: {
            const auto record = state.bx;
            if (record < 0 || record >= count) {
                // GET_ATTR returns AX=0, leaves BX alone; wrapper MOV DX,BX.
                state.ax = 0;
                state.dx = state.bx;
                return;
            }
            const auto [category, residual] = itemAttribute(state, record);
            state.ax = category;
            state.dx = (residual & 1) != 0 ? 1 : 0;
            return;
        }
        case 4:
        case 6: {
            const auto record = state.bx;
            if (record < 0 || record >= count) return;
            const auto [category, residual] = itemAttribute(state, record);
            if (category <= 3) clearEquippedCategory(state, category);
            const auto raw = readVariable(state, itemKey("ITEM_ATTR", record));
            writeVariable(state, itemKey("ITEM_ATTR", record), raw | 1);
            // BBCTOOL3 ITEM_SRCH publishes physical AX and DX (not BX).
            // SOUBI_CHANGE leaves AX=category for non-owner records, DX from
            // GET_ATTR (categories 4/5) or EQUIP_CLEAR (categories 0..3).
            state.ax = category;
            state.dx = category <= 3 ? category * 1000 : residual;
            if (category >= 1 && category <= 3) {
                const auto result = installEquipmentOwner(state, category, record);
                if (result.lastValue) state.dx = *result.lastValue;
                // STR_PROG_UP returns AX=0/1; the dress path then sets AX
                // to DRESS_ICON-42. The failure path's physical DX can be
                // the original symbol segment and is not fully modeled.
                state.ax = category == 3 ? readVariable(state, "DRESS_NUM") : result.status;
            }
            return;
        }
        case 5: {
            const auto category = state.bx;
            // SOUBI_CLEAR loads AX=IT_ATTRB even for non-equipment categories.
            state.ax = category;
            if (category < 0 || category > 3) return;
            clearEquippedCategory(state, category);
            state.dx = category * 1000;
            const auto result = clearEquipmentOwner(state, category);
            if (category >= 1 && category <= 3) {
                if (result.lastValue) state.dx = *result.lastValue;
                // STR_FILL clears AL after STR_PROG_DOWN.
                state.ax = 0;
            }
            return;
        }
        default:
            return;
        }
    });
    nativeApi_.registerFunction("ITEMST", [this,selectorBlink](PmBasicAbiState& state) {
        // KOSO/BBCTOOL3.ASM ITEMST -> WIDMULT2N -> BACK_S_LOAD:
        // restore every captured card *except* the selected one, then retain
        // the selected visual until ITEMST(99) -> WIDMULT2NCLEAR.
        // The source card is now drawn into the live page before selection;
        // retain its logical metadata for input and save/checkpoint consumers.
        if (state.ax == 99) {
            restoreWIDMULTBackups(state, -1, true);
            item_.selectedBacking = RetailSelectedItemBacking{};
            writeVariable(state, "PM2_WIDMULT_RETAINED", 0);
            writeVariable(state, "ISITM", 0);
            return;
        }
        const int type = state.ax;
        if (type < 1 || type > 4) {
            throw Error("ITEMST WIDMULT2N type is outside source 1..4 range");
        }
        const auto count = std::clamp(readVariable(state, "ITEMID_CNT"), 0, 256);
        if (count > 0 && readVariable(state, "PM2_WIDMULT_PENDING") != 2) {
            const int capacity = type == 1 ? 12 : type == 4 ? 10 : 16;
            const int pages = (count + capacity - 1) / capacity;
            const int page = readVariable(state, "PAGE_CURRENT");
            if (!item_.pageEnabled || page < 0 || page >= pages) writeVariable(state, "PAGE_CURRENT", 0);
            item_.page = readVariable(state, "PAGE_CURRENT");
            captureWIDMULTBackups(state, type, count);
            drawWIDMULTPage(state, type, count);
            writeVariable(state, "PM2_WIDMULT_PENDING", 2);
            writeVariable(state,"PM2_WIDMULT_FOCUS",-1);
            writeVariable(state,"PM2_WIDMULT_GROUPS_VALID",0);
            writeVariable(state,"PM2_WIDMULT_POINTER_MODE",0);
        }
        const auto setSelection = [this, &state, type, count](int selected) {
            setItemSelectorFocus(-1);
            const int cap=type==1?12:type==4?10:16,base=readVariable(state,"PAGE_CURRENT")*cap;
            const bool extension=item_.functionEnabled&&(selected==-2||selected==-3);
            if(!extension&&(selected<base||selected>=std::min(count,base+cap)))selected=-1;
            writeVariable(state, "ISITM", selected);
            item_.selectedBacking = RetailSelectedItemBacking{};
            if (selected >= 0 && selected < count) {
                auto& carry = item_.selectedBacking;
                carry.active = true;
                carry.type = type;
                carry.selectedIndex = selected;
                carry.sourceCount = count;
                carry.page = std::clamp(readVariable(state, "PAGE_CURRENT"), 0, 255);
                auto& entry = carry.entry;
                entry.sourceIndex = selected;
                entry.selected = true;
                const auto key = [selected](const char* name) {
                    return std::string(name) + '[' + std::to_string(selected) + ']';
                };
                entry.icon = readVariable(state, key("ITEMID_TBL2"));
                entry.gold = readVariable(state, key("ITEMID_TBL3"));
                entry.name = readStringVariable(state, key("ITEMID_TBL1"));
                entry.help = readStringVariable(state, key("ITEMID_TBL4"));
                entry.value1 = readVariable(state, key("ITEMID_TBL5"));
                entry.text2 = readStringVariable(state, key("ITEMID_TBL6"));
                entry.value2 = readVariable(state, key("ITEMID_TBL7"));
            }
            writeVariable(state, "PM2_WIDMULT_RETAINED",
                          item_.selectedBacking.active ? 1 : 0);
            writeVariable(state, "PM2_WIDMULT_RETAINED_INDEX",
                          item_.selectedBacking.selectedIndex);
            const int capacity = type == 1 ? 12 : type == 4 ? 10 : 16;
            const int page = std::clamp(readVariable(state, "PAGE_CURRENT"), 0, 255);
            const int slot = selected >= 0 && selected < count ? selected - page * capacity : -1;
            restoreWIDMULTBackups(state, slot);
            writeVariable(state, "PM2_WIDMULT_PENDING", 0);
        };
        std::optional<int> selected;
        if(readVariable(state,"PM2_WIDMULT_BLINK_PHASE")==0){
            if(!dialogSelections_.empty()){selected=dialogSelections_.front();dialogSelections_.pop_front();}
            else if(dialogSelection_){selected=*dialogSelection_;dialogSelection_.reset();}
        }
        if(selectorBlink(state,type,count,selected))return;
        if (count == 0) {
            setSelection(-1);
        } else if(selected) {
            setSelection(*selected);
        } else if (!interactive_) {
            const int capacity=type==1?12:type==4?10:16;
            setSelection(readVariable(state,"PAGE_CURRENT")*capacity);
        } else {
            // BBC_ITEMST copies WIDINM to ISITM only after WIDMULT2N
            // returns. A suspended selector must not publish a result.
            state.yield = true;
            state.yieldReason = "ITEMST item selection";
            state.repeatOnYield = true;
        }
    });
}

} // namespace pm2
