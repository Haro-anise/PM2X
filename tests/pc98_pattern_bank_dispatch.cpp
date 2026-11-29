#include "pm2/pc98_script_session.hpp"
#include "pm2/script_provider.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace fs = std::filesystem;

static void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

static void appendLe(std::string& bytes, unsigned value, int width = 2) {
    for (int i = 0; i < width; ++i) {
        bytes.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
    }
}

static std::string record(unsigned attribute, unsigned width, unsigned height,
                          const std::string& payload) {
    std::string bytes;
    for (const auto field : {attribute, 0U, 0U, width, height,
                             static_cast<unsigned>(payload.size())}) {
        appendLe(bytes, field);
    }
    return bytes + payload;
}

static void writeDuplicateEntryLbx(const fs::path& path,
                                   const std::string& first,
                                   const std::string& second) {
    // Put the first directory entry at a nonzero file offset.
    auto bytes = second + first;
    const auto directoryOffset = static_cast<unsigned>(bytes.size());
    const auto entry = [&](unsigned offset, unsigned size) {
        bytes.append("ARCH.PT1");
        bytes.append(4, ' ');
        appendLe(bytes, offset, 4);
        appendLe(bytes, size, 4);
    };
    entry(static_cast<unsigned>(second.size()), static_cast<unsigned>(first.size()));
    entry(0, static_cast<unsigned>(second.size()));
    appendLe(bytes, 2);
    appendLe(bytes, directoryOffset, 4);
    std::ofstream(path, std::ios::binary) << bytes;
}

static void runToEnd(pm2::Pc98ScriptSession& session) {
    for (int i = 0; i < 16 && session.active(); ++i) {
        const auto result = session.step(10000);
        check(result.reason != pm2::RuntimeResult::StopReason::UnsupportedStatement,
              "pattern-bank command unsupported");
    }
    check(!session.active(), "pattern-bank script did not finish");
}

static void checkBoundedReads(const fs::path& root) {
    std::string compressed;
    for (const unsigned word : {2U, 0xffffU, 0x0101U, 0x8062U, 2U, 0U}) {
        appendLe(compressed, word);
    }
    // Bank 13 has 5,532 bytes. The seed consumes 24 encoded bytes
    // despite having 200 bytes of decoded pixels.
    const auto seed = record(2, 1, 50, compressed);
    const auto fit = record(1, 6, 229, std::string(5496, '\1'));
    const auto tiny = record(1, 1, 1, std::string(4, '\x80'));
    check(seed.size() + fit.size() == 5532U, "wrong boundary fixture size");
    std::ofstream(root / "SEED.PT1", std::ios::binary) << seed;
    std::ofstream(root / "SEEDCOPY.PT1", std::ios::binary) << seed;
    std::ofstream(root / "FIT.PT1", std::ios::binary) << fit;
    std::ofstream(root / "EXTRA.PT1", std::ios::binary) << fit << tiny;
    std::ofstream(root / "CUT.PT1", std::ios::binary) << tiny << fit;
    const auto bank14Prefix =
        record(1, 16, 199, std::string(12736, '\1')) +
        record(1, 4, 1, std::string(16, '\1'));
    check(seed.size() + bank14Prefix.size() == 12800U,
          "wrong checkpoint boundary fixture size");
    std::ofstream(root / "RESUME.PT1", std::ios::binary) << bank14Prefix << tiny;
    writeDuplicateEntryLbx(root / "TEST.LBX", fit + tiny, tiny);

    std::ofstream(root / "F1PT.GNX", std::ios::binary)
        << "PTBK(13)\r\nPTLD(\"SEED\")\r\nPTLA(\"FIT\")\r\n"
           "FITFLAG=FLAGERROR\r\nFITERR=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,0)\r\nFITOLD=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,1)\r\nFITNEW=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,2)\r\nFITEND=PM2_PT_LAST_ERROR\r\n"
           "PTLD(\"SEED\")\r\nPTLA(\"EXTRA\")\r\n"
           "EXTRAFLAG=FLAGERROR\r\nEXTRAERR=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,0)\r\nEXTRAOLD=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,1)\r\nEXTRANEW=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,2)\r\nEXTRAEND=PM2_PT_LAST_ERROR\r\n"
           "PTBK(14)\r\nPTLD(\"SEED\")\r\nPTBK(13)\r\n"
           "MARK=1\r\n"
           "PTX(0,0,0)\r\nRESTOLD=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,1)\r\nRESTNEW=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,2)\r\nRESTEND=PM2_PT_LAST_ERROR\r\n"
           "PTLA(\"CUT\")\r\nFULLERR=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,2)\r\nFULLEND=PM2_PT_LAST_ERROR\r\n"
           "PTBK(14)\r\nPTLA(\"RESUME\")\r\n"
           "RESERR=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,2)\r\nRESTAIL=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,3)\r\nRESEND=PM2_PT_LAST_ERROR\r\n"
           "PTBK(13)\r\nPTLD(\"SEEDCOPY\")\r\nPTLA(\"CUT\")\r\n"
           "CUTFLAG=FLAGERROR\r\nCUTERR=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,0)\r\nCUTOLD=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,1)\r\nCUTEND=PM2_PT_LAST_ERROR\r\n"
           "FLAGERROR=0\r\nPTLA(\"ARCH\")\r\n"
           "ARCHFLAG=FLAGERROR\r\nARCHERR=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,2)\r\nARCHTAIL=PM2_PT_LAST_ERROR\r\n"
           "PTBK(16)\r\nPTLD(\"SEEDCOPY\")\r\n"
           "PTGT(0,0,9,360)\r\nCAPREC=PM2_PT_CAPTURE_RECORD\r\n"
           "CAPERR=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,0)\r\nCAPOLD=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,1)\r\nCAPNEW=PM2_PT_LAST_ERROR\r\n"
           "PTGT(0,0,1,1)\r\nEXCAPERR=PM2_PT_LAST_ERROR\r\n"
           "PTX(0,0,2)\r\nCAPEND=PM2_PT_LAST_ERROR\r\nRET\r\n";
    auto provider = pm2::ScriptProvider::open(root);
    pm2::Pc98ScriptSession session(provider);
    session.setInteractive(false);
    session.start("F1PT.GNX");
    for (int i = 0; i < 256 && session.runtime().variable("MARK") == 0; ++i) {
        session.step(1);
    }
    check(session.runtime().variable("MARK") == 1, "checkpoint marker not reached");
    const auto& vm = session.runtime();
    check(vm.variable("FITFLAG") == 0 && vm.variable("FITERR") == 0 &&
          vm.variable("FITOLD") == 0 && vm.variable("FITNEW") == 0 &&
          vm.variable("FITEND") == 1,
          "exact fit must use encoded length and retain both records");
    check(vm.variable("EXTRAFLAG") == 0 && vm.variable("EXTRAERR") == 0 &&
          vm.variable("EXTRAOLD") == 0 && vm.variable("EXTRANEW") == 0 &&
          vm.variable("EXTRAEND") == 1,
          "loose read must stop after the complete record at the bank limit");
    fs::remove(root / "SEED.PT1");
    auto& restored = session;
    runToEnd(restored);
    const auto& resumed = restored.runtime();
    check(resumed.variable("RESTOLD") == 0 && resumed.variable("RESTNEW") == 0 &&
          resumed.variable("RESTEND") == 1 && resumed.variable("FULLERR") == 0 &&
          resumed.variable("FULLEND") == 1,
          "restored bank must keep the bounded prefix and remain full");
    check(resumed.variable("RESERR") == 0 && resumed.variable("RESTAIL") == 0 &&
          resumed.variable("RESEND") == 1,
          "restored compressed record must retain its encoded length");
    check(resumed.variable("CUTFLAG") == 120 && resumed.variable("CUTERR") == 120 &&
          resumed.variable("CUTOLD") == 0 && resumed.variable("CUTEND") == 1,
          "cut payload must fail without appending or overwriting records");
    check(resumed.variable("ARCHFLAG") == 0 && resumed.variable("ARCHERR") == 0 &&
          resumed.variable("ARCHTAIL") == 0,
          "archive path must read the first matching entry at its recorded offset");
    // 24 seeded bytes + 12-byte header + 12,960 capture bytes + 2 for
    // the terminator fit in the 13,000-byte bank. Decoded size does not.
    check(resumed.variable("CAPREC") == 1 && resumed.variable("CAPERR") == 0 &&
          resumed.variable("CAPOLD") == 0 && resumed.variable("CAPNEW") == 0,
          "capture must use the encoded length of existing bank records");
    check(resumed.variable("EXCAPERR") == 1 && resumed.variable("CAPEND") == 1,
          "capture beyond capacity must leave the bank record list intact");
}

static void checkAppendedMaskPair(const fs::path& root) {
    std::string packedMask;
    for (unsigned word : {1U, 0U, 0U}) appendLe(packedMask, word);
    const auto mask = record(3, 1, 2, packedMask);
    std::string pixels(8, '\0');
    pixels[0] = pixels[1] = static_cast<char>(0xff);
    const auto image = record(1, 1, 2, pixels);
    std::ofstream(root / "MASK.PT1", std::ios::binary) << mask;
    std::ofstream(root / "IMAGE.PT1", std::ios::binary) << image;
    std::ofstream(root / "PAIR.PT1", std::ios::binary) << mask << image;
    std::vector<std::uint8_t> expected;
    for (const bool split : {false, true}) {
        std::ofstream(root / "F1PT.GNX", std::ios::binary)
            << (split ? "PTLD(\"MASK\")\r\nPTLA(\"IMAGE\")\r\n"
                      : "PTLD(\"PAIR\")\r\n")
            << "PTM(3,4,0)\r\nERR=PM2_PT_LAST_ERROR\r\nRET\r\n";
        auto provider = pm2::ScriptProvider::open(root);
        pm2::Pc98ScriptSession session(provider);
        session.setInteractive(false);
        session.start("F1PT.GNX");
        runToEnd(session);
        check(session.runtime().variable("ERR") == 0,
              "mask and next bank record must work across appended files");
        const auto& page = session.videoState().legacyWritePage();
        check(page.indexedPixels[4U * 640U + 24U] == 1,
              "mask pair did not draw the expected source pixel");
        if (!split) expected = page.indexedPixels;
        else check(page.indexedPixels == expected,
                   "appended mask pair differs from one-file pair");
    }
}

static void checkIndependentMaskPasses(const fs::path& root) {
    std::string background(48, '\0');
    std::fill_n(background.begin() + 12, 12, static_cast<char>(0xff));
    std::ofstream(root / "BASE.PT1", std::ios::binary)
        << record(1, 6, 2, background);

    std::string packedMask;
    for (unsigned word : {1U, 0U, 0U}) appendLe(packedMask, word);
    auto mask = record(3, 1, 2, packedMask);
    mask[2] = 2;
    std::string pixels(8, '\0');
    pixels[0] = static_cast<char>(0x80);
    auto image = record(1, 1, 2, pixels);
    image[2] = 4;

    std::ofstream(root / "ODD.PT1", std::ios::binary) << mask << image;
    std::ofstream(root / "JUSTMASK.PT1", std::ios::binary) << mask;
    std::ofstream(root / "NOMASK.PT1", std::ios::binary) << image << image;

    const auto run = [&](const char* resource, int expectedStatus,
                         const char* put = "PTMF(0,0,0)") {
        std::ofstream(root / "F1PT.GNX", std::ios::binary)
            << "PTLD(\"BASE\")\r\nPTX(0,0,0)\r\nPTLD(\"" << resource
            << "\")\r\n" << put << "\r\nERR=PM2_PT_LAST_ERROR\r\nRET\r\n";
        auto provider = pm2::ScriptProvider::open(root);
        pm2::Pc98ScriptSession session(provider);
        session.setInteractive(false);
        session.start("F1PT.GNX");
        runToEnd(session);
        check(session.runtime().variable("ERR") == expectedStatus,
              "masked put status must follow the last source pass");
        return session.videoState().legacyWritePage().indexedPixels;
    };

    const auto both = run("ODD", 0);
    check(both[15] == 2 && both[16] == 0 && both[24] == 2 &&
          both[32] == 1 && both[33] == 0,
          "PTMF must use separate header positions and replace uncompressed pixels");
    const auto maskOnly = run("JUSTMASK", 1);
    check(maskOnly[16] == 0 && maskOnly[32] == 2,
          "PTMF must keep the mask pass when the image lookup fails");
    const auto imageOnly = run("NOMASK", 0);
    check(imageOnly[16] == 2 && imageOnly[32] == 1 && imageOnly[33] == 0,
          "PTMF must execute the image pass after a non-mask record");
    const auto cropped = run("ODD", 0, "PTMFX(0,0,0,0,1,1,1)");
    check(cropped[16] == 0 && cropped[640 + 16] == 2 &&
          cropped[32] == 1 && cropped[640 + 32] == 0,
          "PTMFX must crop the mask at its anchor and put the entire raw image");
}

static void checkEveryBankBoundary(const fs::path& root) {
    constexpr unsigned capacities[]{
        65532, 21998, 34528, 9002, 32738, 32792, 32700, 19990, 19920,
        43532, 51532, 32766, 32764, 5532, 12800, 13800, 13000, 10000,
        16000, 21800, 21800, 21800, 8500, 52200, 30976,
    };
    const auto tiny = record(1, 1, 1, std::string(4, '\1'));
    for (unsigned bank = 0; bank < 25; ++bank) {
        // Unknown attributes retain their encoded bytes without decoding.
        // This permits testing every even byte capacity, including 2 mod 4.
        const auto full = record(5, 1, 1, std::string(capacities[bank] - 12, '\1'));
        std::ofstream(root / "BOUND.PT1", std::ios::binary) << full << tiny;
        std::ofstream(root / "F1PT.GNX", std::ios::binary)
            << "PTBK(" << bank << ")\r\nPTLD(\"BOUND\")\r\n"
               "LOADERR=PM2_PT_LAST_ERROR\r\n"
               "PTX(0,0,1)\r\nTAILERR=PM2_PT_LAST_ERROR\r\nRET\r\n";
        auto provider = pm2::ScriptProvider::open(root);
        pm2::Pc98ScriptSession session(provider);
        session.setInteractive(false);
        session.start("F1PT.GNX");
        runToEnd(session);
        check(session.runtime().variable("LOADERR") == 0,
              "whole-record read failed at a bank boundary");
        check(session.runtime().variable("TAILERR") == 1,
              "loose read exposed a record beyond a bank boundary");
    }
}

static void checkCaptureRespectsSelectedBankCapacity(const fs::path& root) {
    // Bank 13 has 5,532 source bytes; even an empty bank cannot fit this
    // 80x20-byte PT1 capture (12-byte header + 6,400 plane bytes).
    std::ofstream(root / "F1PT.GNX", std::ios::binary)
        << "PTBK(13)\r\nPTGT(0,0,80,20)\r\n"
           "CAPREC=PM2_PT_CAPTURE_RECORD\r\nCAPERR=PM2_PT_LAST_ERROR\r\nRET\r\n";
    auto provider = pm2::ScriptProvider::open(root);
    pm2::Pc98ScriptSession session(provider);
    session.setInteractive(false);
    session.start("F1PT.GNX");
    runToEnd(session);
    check(session.runtime().variable("CAPREC") == -1 &&
          session.runtime().variable("CAPERR") != 0,
          "PTGT must reject a capture that exceeds the selected bank's PARTBUF span");
}

static void checkCaptureRejectsWrappedLength(const fs::path& root) {
    // 80*205*4 = 65,600 bytes. VRAMGET's 16-bit shifts reduce BCOUNT to 64;
    // the host retains a safe error instead of wrapping across the segment.
    std::ofstream(root / "F1PT.GNX", std::ios::binary)
        << "PTBK(0)\r\nPTGT(0,0,80,205)\r\n"
           "CAPREC=PM2_PT_CAPTURE_RECORD\r\nCAPERR=PM2_PT_LAST_ERROR\r\nRET\r\n";
    auto provider = pm2::ScriptProvider::open(root);
    pm2::Pc98ScriptSession session(provider);
    session.setInteractive(false);
    session.start("F1PT.GNX");
    runToEnd(session);
    check(session.runtime().variable("CAPREC") == -1 &&
          session.runtime().variable("CAPERR") != 0,
          "PTGT must reject a capture whose 16-bit PARTST length would wrap");
    const auto partbuf = session.videoState().videoRamBacking("PARTBUF");
    for (std::uint32_t offset = 0; offset < 12U; ++offset)
        check(partbuf->readAlignedOffset(offset) == 0U,
              "rejected wrapped PTGT must not write a partial PARTST header");
}

static void checkEncodedLengthAfterRecordMoveAndRestore(const fs::path& root) {
    std::string compressed;
    for (const unsigned word : {2U, 0xffffU, 0x0101U, 0x8062U, 2U, 0U}) {
        appendLe(compressed, word);
    }
    // This compressed image occupies a 24-byte bank record but expands to
    // 200 plane bytes. C1PATTPD drops the preceding 16-byte record, leaving
    // exactly 12,976 bytes available in ordinary bank 16.
    const auto prefix = record(1, 1, 1, std::string(4, '\1'));
    const auto packed = record(2, 1, 50, compressed);
    const auto movedBank = prefix + packed;
    // 12-byte header + 4*40*81 bytes = 12,972: this fits the true remaining
    // bank space, but would be cut if the moved packed record were charged
    // its decoded 200-byte size instead of its 24 encoded bytes.
    const auto afterMove = record(1, 40, 81, std::string(12960, '\1'));
    check(prefix.size() == 16U && packed.size() == 24U &&
              movedBank.size() == 40U && afterMove.size() == 12972U,
          "wrong encoded-length record-move fixture sizes");
    std::ofstream(root / "MOVE.PT1", std::ios::binary) << movedBank;
    std::ofstream(root / "MOVEFIT.PT1", std::ios::binary) << afterMove;
    std::ofstream(root / "F1PT.GNX", std::ios::binary)
        << "PTBK(16)\r\nPTLD(\"MOVE\")\r\n"
           "C1PATTPD(0,0,1)\r\nMOVED_COUNT=PM2_PT_RECORD_COUNT\r\n"
           "PTX(0,0,0)\r\nMOVED_HIT=PM2_PT_LAST_ERROR\r\nMARK=1\r\n"
           "PTLA(\"MOVEFIT\")\r\nFITFLAG=FLAGERROR\r\n"
           "FITERR=PM2_PT_LAST_ERROR\r\nPTX(0,0,1)\r\n"
           "FITHIT=PM2_PT_LAST_ERROR\r\nPTX(0,0,2)\r\n"
           "FITEND=PM2_PT_LAST_ERROR\r\nRET\r\n";

    auto provider = pm2::ScriptProvider::open(root);
    pm2::Pc98ScriptSession live(provider);
    live.setInteractive(false);
    live.start("F1PT.GNX");
    for (int i = 0; i < 128 && live.runtime().variable("MARK") == 0; ++i) {
        const auto result = live.step(1);
        check(result.reason != pm2::RuntimeResult::StopReason::UnsupportedStatement,
              "encoded-length move command unsupported");
    }
    check(live.runtime().variable("MARK") == 1,
          "record move checkpoint marker not reached");
    auto& restored = live;
    runToEnd(restored);
    const auto& vm = restored.runtime();
    check(vm.variable("MOVED_COUNT") == 1 &&
              vm.variable("MOVED_HIT") == 0,
          "C1PATTPD must retain the selected compressed record as record zero");
    check(vm.variable("FITFLAG") == 0 && vm.variable("FITERR") == 0 &&
              vm.variable("FITHIT") == 0 && vm.variable("FITEND") == 1,
          "PTLA after checkpoint restore must charge the moved record's encoded length");
}

static void checkPt1PlaneOrders(const fs::path& root) {
    constexpr unsigned widthBytes = 3;
    constexpr unsigned height = 2;
    const std::string payload{
        static_cast<char>(0x80), static_cast<char>(0x01), static_cast<char>(0x55),
        static_cast<char>(0x18), static_cast<char>(0xa5), static_cast<char>(0xc0),
        static_cast<char>(0x01), static_cast<char>(0x80), static_cast<char>(0xe0),
        static_cast<char>(0x2a), static_cast<char>(0x42), static_cast<char>(0x09),
        static_cast<char>(0xff), static_cast<char>(0x00), static_cast<char>(0x81),
        static_cast<char>(0x00), static_cast<char>(0x7e), static_cast<char>(0x24),
        static_cast<char>(0x33), static_cast<char>(0xcc), static_cast<char>(0xf0),
        static_cast<char>(0x87), static_cast<char>(0x18), static_cast<char>(0x5a),
    };
    std::ofstream(root / "ASYM.PT1", std::ios::binary)
        << record(1, widthBytes, height, payload);
    std::string compressedPayload;
    appendLe(compressedPayload, static_cast<unsigned>(payload.size() / 2U));
    compressedPayload += payload;
    appendLe(compressedPayload, 0U);
    std::ofstream(root / "COMP.PT1", std::ios::binary)
        << record(2, widthBytes, height, compressedPayload);
    std::ofstream(root / "F1PT.GNX", std::ios::binary)
        << "PTBK(0)\r\nPTLD(\"ASYM\")\r\nPTX(1,2,0)\r\n"
           "PTLD(\"COMP\")\r\nPTX(5,4,0)\r\n"
           "DONE=1\r\nRET\r\n";

    auto provider = pm2::ScriptProvider::open(root);
    pm2::Pc98ScriptSession session(provider);
    session.setInteractive(false);
    session.start("F1PT.GNX");
    runToEnd(session);
    const auto& pixels = session.videoState().legacyWritePage().indexedPixels;
    constexpr std::size_t planeBytes = widthBytes * height;
    for (const auto& [baseX, baseY] :
         {std::pair<unsigned, unsigned>{8U, 2U}, {40U, 4U}}) {
        for (unsigned row = 0; row < height; ++row) {
            for (unsigned byteX = 0; byteX < widthBytes; ++byteX) {
                for (unsigned dot = 0; dot < 8; ++dot) {
                    const auto bit = static_cast<std::uint8_t>(0x80U >> dot);
                    std::uint8_t expected = 0;
                    // VRAMPUT_PLN reads raw records across a row.
                    // MTXVRF reads compressed records down a byte column.
                    const auto planeIndex = baseX == 8U
                        ? row * widthBytes + byteX
                        : byteX * height + row;
                    for (unsigned plane = 0; plane < 4; ++plane) {
                        const auto offset = plane * planeBytes + planeIndex;
                        if ((static_cast<std::uint8_t>(payload[offset]) & bit) != 0U) {
                            expected = static_cast<std::uint8_t>(expected | (1U << plane));
                        }
                    }
                    const auto x = static_cast<std::size_t>(baseX + byteX * 8U + dot);
                    const auto y = static_cast<std::size_t>(baseY + row);
                    const auto actual = pixels[y * 640U + x];
                    if (actual != expected) {
                        std::cerr << "PT1 row order origin=" << baseX << ',' << baseY
                                  << " row=" << row << " byte=" << byteX
                                  << " dot=" << dot << " actual="
                                  << static_cast<int>(actual) << " expected="
                                  << static_cast<int>(expected) << '\n';
                        check(false,
                              "PT1 source rows must follow VRAMPUT_PLN's sequential row copies");
                    }
                }
            }
        }
    }
    check(session.runtime().variable("DONE") == 1,
          "row-major PT1 source fixture did not complete");
}

static void checkPt1VramByteRowSpill(const fs::path& root) {
    std::string payload(8, '\0');
    payload[0] = static_cast<char>(0x80);
    payload[1] = static_cast<char>(0x40);
    std::ofstream(root / "EDGE.PT1", std::ios::binary)
        << record(1, 2, 1, payload);
    std::vector<std::uint8_t> normalPixels;
    for (const bool overlap : {false, true}) {
        std::ofstream(root / "F1PT.GNX", std::ios::binary)
            << "PTBK(0)\r\n"
            << (overlap ? "PTMD(1)\r\n" : "")
            << "PTLD(\"EDGE\")\r\nPTX(79,0,0)\r\n"
            << (overlap ? "PTMD(0)\r\n" : "") << "RET\r\n";

        auto provider = pm2::ScriptProvider::open(root);
        pm2::Pc98ScriptSession session(provider);
        session.setInteractive(false);
        session.start("F1PT.GNX");
        runToEnd(session);
        const auto& pixels = session.videoState().legacyWritePage().indexedPixels;
        check(pixels[632U] == 1U,
              "VRAM byte-edge fixture did not draw its visible final screen byte");
        check(pixels[640U + 1U] == 1U,
              "VRAMPUT_PLN linear copy must spill the next byte to next scanline x=1");
        if (!overlap) {
            normalPixels = pixels;
        } else {
            check(pixels == normalPixels,
                  "PTMD overlap and normal PTX must agree after the full edge transfer");
        }
    }
}

static void checkCompressedOverlapColumnMask(const fs::path& root) {
    std::string payload;
    appendLe(payload, 12); // literal words, four planes of 2 bytes x 3 rows
    payload.append(6, '\xff');
    payload.append(18, '\0');
    appendLe(payload, 0);
    std::ofstream(root / "COLMASK.PT1", std::ios::binary)
        << record(2, 2, 3, payload);
    std::ofstream(root / "F1PT.GNX", std::ios::binary)
        << "PTLD(\"COLMASK\")\r\nPTMD(1)\r\nPTX(0,0,0)\r\nRET\r\n";
    auto provider = pm2::ScriptProvider::open(root);
    pm2::Pc98ScriptSession session(provider);
    session.setInteractive(true);
    session.start("F1PT.GNX");
    session.setHostTick60(0);
    const auto result = session.step(10000);
    check(result.nativeCall && result.nativeCall->abi.yield,
          "compressed overlap did not yield");
    const auto& pixels = session.videoState().legacyWritePage().indexedPixels;
    // First two phases are immediate. Source column 0 starts at mask 0xef,
    // column 1 continues after three ROL 2 operations (six bit positions).
    for (int x = 0; x < 8; ++x) {
        check(pixels[x] == (x == 3 || x == 6 ? 1 : 0),
              "compressed overlap first-column mask mismatch");
        check(pixels[8 + x] == (x == 0 || x == 5 ? 1 : 0),
              "compressed overlap must continue mask rotation across columns");
    }
}

static void checkPtmdOverlapTiming(const fs::path& root) {
    std::string basePixels(16, '\0');
    std::fill_n(basePixels.begin(), 4, static_cast<char>(0xff));
    std::string overlayPixels(16, '\0');
    std::fill_n(overlayPixels.begin() + 4, 4, static_cast<char>(0xff));
    std::ofstream(root / "BASE.PT1", std::ios::binary)
        << record(1, 2, 2, basePixels);
    std::ofstream(root / "OVER.PT1", std::ios::binary)
        << record(1, 2, 2, overlayPixels);
    std::ofstream(root / "F1PT.GNX", std::ios::binary)
        << "PTBK(0)\r\nPTLD(\"BASE\")\r\nPTX(0,0,0)\r\n"
           "PTMD(1)\r\nPTLD(\"OVER\")\r\nPTX(0,0,0)\r\n"
           "PTMD(0)\r\nDONE=1\r\nRET\r\n";

    auto provider = pm2::ScriptProvider::open(root);
    pm2::Pc98ScriptSession session(provider);
    session.setInteractive(true);
    session.start("F1PT.GNX");
    session.setHostTick60(0);
    auto result = session.step(10000);
    check(result.nativeCall && result.nativeCall->name == "PTX" &&
              result.nativeCall->abi.yield &&
              result.nativeCall->abi.repeatOnYield,
          "PTMD(1) PTX must expose its first overlap wait");

    const auto pixel = [&](int x, int y = 0) {
        return session.videoState().legacyWritePage().indexedPixels[
            static_cast<std::size_t>(y) * 640U +
            static_cast<std::size_t>(x)];
    };
    constexpr int firstRowDots[]{3, 6};
    constexpr int secondRowDots[]{1, 4};
    for (int x = 0; x < 16; ++x) {
        const int row = x / 8;
        const int column = x % 8;
        const bool replaced = row == 0
            ? std::find(std::begin(firstRowDots), std::end(firstRowDots), column) !=
                  std::end(firstRowDots)
            : std::find(std::begin(secondRowDots), std::end(secondRowDots), column) !=
                  std::end(secondRowDots);
        check(pixel(column, row) == (replaced ? 2 : 1) &&
                  pixel(column + 8, row) == (replaced ? 2 : 1),
              "first two BBMASK phases must rotate per scanline and repeat per byte");
    }
    check(pixel(3) == 2 && pixel(6) == 2 &&
              pixel(1, 1) == 2 && pixel(4, 1) == 2,
          "first two BBMASK phases must replace only their selected dots");
    check(session.runtime().variable("PM2_TIMER1_REMAINING") == 4,
          "PTMD overlap must wait four V-SYNC ticks between mask phases");

    check(session.resumeHostWait("PTX"),
          "cannot retry a same-tick PTMD overlap wait");
    result = session.step(10000);
    check(result.nativeCall && result.nativeCall->name == "PTX" &&
              result.nativeCall->abi.yield &&
              session.runtime().variable("PM2_PT_OVERLAP_PHASE") == 2,
          "same-tick PTX retry must not consume an overlap phase");

    auto& restored = session;
    constexpr int selectedDots[]{3, 6, 1, 4, 7, 2, 5, 0};
    constexpr int selectedSecondRow[]{1, 4, 7, 2, 5, 0, 3, 6};
    for (int phase = 2; phase < 8; ++phase) {
        const auto tick = static_cast<std::uint64_t>((phase - 1) * 4);
        restored.setHostTick60(tick);
        check(restored.resumeHostWait("PTX"),
              "cannot resume the pending PTMD overlap phase");
        result = restored.step(10000);
        check(result.nativeCall && result.nativeCall->name == "PTX" &&
                  result.nativeCall->abi.yield,
              "PTMD overlap returned before the final timer wait");
        for (int x = 0; x < 8; ++x) {
            const bool replaced = std::find(std::begin(selectedDots),
                                            std::begin(selectedDots) + phase + 1,
                                            x) != std::begin(selectedDots) + phase + 1;
            const bool secondRowReplaced = std::find(
                std::begin(selectedSecondRow),
                std::begin(selectedSecondRow) + phase + 1,
                x) != std::begin(selectedSecondRow) + phase + 1;
            check(restored.videoState().legacyWritePage().indexedPixels[
                      static_cast<std::size_t>(x)] == (replaced ? 2 : 1) &&
                      restored.videoState().legacyWritePage().indexedPixels[
                          640U + static_cast<std::size_t>(x)] ==
                          (secondRowReplaced ? 2 : 1) &&
                      restored.videoState().legacyWritePage().indexedPixels[
                          static_cast<std::size_t>(x + 8)] ==
                          (replaced ? 2 : 1) &&
                      restored.videoState().legacyWritePage().indexedPixels[
                          640U + static_cast<std::size_t>(x + 8)] ==
                          (secondRowReplaced ? 2 : 1),
                  "PTMD overlap checkpoint resumed with the wrong dot mask");
        }
    }
    restored.setHostTick60(28);
    check(restored.resumeHostWait("PTX"),
          "cannot resume the final PTMD overlap timer wait");
    runToEnd(restored);
    check(restored.runtime().variable("DONE") == 1 &&
              restored.runtime().variable("PM2_PT_OVERLAP_PENDING") == 0,
          "PTMD overlap must finish after the final four-tick wait");
    check(restored.runtime().variable("PM2_PT_PIXEL_COUNT") == 32,
          "completed PTMD overlap must report its full clipped rectangle");
    for (int x = 0; x < 8; ++x) {
        for (int y = 0; y < 2; ++y) {
            for (int byte = 0; byte < 2; ++byte) {
                check(restored.videoState().legacyWritePage().indexedPixels[
                          static_cast<std::size_t>(y) * 640U +
                          static_cast<std::size_t>(byte * 8 + x)] == 2,
                      "PTMD overlap did not replace the complete source byte");
            }
        }
    }
}

static void checkPtmdOverlapPtfOffset(const fs::path& root) {
    std::string basePixels(16, '\0');
    std::fill_n(basePixels.begin(), 4, static_cast<char>(0xff));
    std::string overlayPixels(16, '\0');
    std::fill_n(overlayPixels.begin() + 4, 4, static_cast<char>(0xff));
    auto offsetOverlay = record(1, 2, 2, overlayPixels);
    offsetOverlay[2] = 1;
    offsetOverlay[4] = 1;
    std::ofstream(root / "BASE.PT1", std::ios::binary)
        << record(1, 2, 2, basePixels);
    std::ofstream(root / "OVER.PT1", std::ios::binary) << offsetOverlay;
    std::ofstream(root / "F1PT.GNX", std::ios::binary)
        << "PTBK(0)\r\nPTLD(\"BASE\")\r\nPTX(0,0,0)\r\n"
           "PTMD(1)\r\nPTLD(\"OVER\")\r\nPTF(0,0,0)\r\n"
           "PTMD(0)\r\nDONE=1\r\nRET\r\n";

    auto provider = pm2::ScriptProvider::open(root);
    pm2::Pc98ScriptSession session(provider);
    session.setInteractive(true);
    session.start("F1PT.GNX");
    session.setHostTick60(0);
    auto result = session.step(10000);
    check(result.nativeCall && result.nativeCall->name == "PTF" &&
              result.nativeCall->abi.yield &&
              result.nativeCall->abi.repeatOnYield,
          "PTMD(1) PTF must expose its first overlap wait");
    check(session.runtime().variable("PM2_PT_X") == 1 &&
              session.runtime().variable("PM2_PT_Y") == 1 &&
              session.runtime().variable("PM2_TIMER1_REMAINING") == 4,
          "PTF overlap must add the PT1 origin and start the four-tick wait");

    auto& restored = session;
    constexpr int selectedDots[]{3, 6, 1, 4, 7, 2, 5, 0};
    constexpr int selectedSecondRow[]{1, 4, 7, 2, 5, 0, 3, 6};
    for (int phase = 2; phase < 8; ++phase) {
        const auto tick = static_cast<std::uint64_t>((phase - 1) * 4);
        restored.setHostTick60(tick);
        check(restored.resumeHostWait("PTF"),
              "cannot resume the pending PTMD PTF phase");
        result = restored.step(10000);
        check(result.nativeCall && result.nativeCall->name == "PTF" &&
                  result.nativeCall->abi.yield,
              "PTMD PTF returned before the final timer wait");
        for (int row = 0; row < 2; ++row) {
            const auto* dots = row == 0 ? selectedDots : selectedSecondRow;
            for (int x = 0; x < 16; ++x) {
                const auto localX = x % 8;
                const bool replaced = std::find(dots, dots + phase + 1,
                                                localX) != dots + phase + 1;
                const auto pageX = static_cast<std::size_t>(8 + x);
                const auto pageY = static_cast<std::size_t>(1 + row);
                const auto underlying = pageY == 1 && pageX < 16U ? 1 : 0;
                const auto expected = replaced ? 2 : underlying;
                const auto actual = restored.videoState().legacyWritePage().indexedPixels[
                    pageY * 640U + pageX];
                if (actual != expected) {
                    std::cerr << "PTF phase=" << phase << " row=" << row
                              << " x=" << x << " actual=" << static_cast<int>(actual)
                              << " expected=" << expected << '\n';
                    check(false, "PTF overlap lost its source origin or dot mask");
                }
            }
        }
    }
    restored.setHostTick60(28);
    check(restored.resumeHostWait("PTF"),
          "cannot resume the final PTMD PTF timer wait");
    runToEnd(restored);
    check(restored.runtime().variable("DONE") == 1 &&
              restored.runtime().variable("PM2_PT_OVERLAP_PENDING") == 0,
          "PTMD PTF did not complete after the final four-tick wait");
    for (int row = 0; row < 2; ++row) {
        for (int x = 0; x < 16; ++x) {
            check(restored.videoState().legacyWritePage().indexedPixels[
                      static_cast<std::size_t>(1 + row) * 640U +
                      static_cast<std::size_t>(8 + x)] == 2,
                  "PTF overlap did not draw the complete offset rectangle");
        }
    }
}

static void checkNativePointerAndLineTarget(const fs::path& root) {
    std::ofstream(root / "NAME.PT1", std::ios::binary)
        << record(1, 1, 1, std::string(4, '\1'));
    std::ofstream(root / "F1PT.GNX", std::ios::binary)
        << "PTBK(0)\r\nPTLD(\"NAME\")\r\nSI=28928\r\nPTLA\r\n"
           "CONTROLERR=PM2_PT_LAST_ERROR\r\nPTX(0,0,1)\r\n"
           "CONTROLHIT=PM2_PT_LAST_ERROR\r\n"
           "PIC(11)\r\nP98F(2,0,1)\r\nGG_LINE(0,0,7,0,5)\r\nRET\r\n";
    auto provider=pm2::ScriptProvider::open(root);
    pm2::Pc98ScriptSession session(provider);
    session.setInteractive(false);session.start("F1PT.GNX");
    auto& vm=const_cast<pm2::PmBasicRuntime&>(session.runtime());
    auto& mem=const_cast<pm2::PmBasicGuestMemory&>(vm.guestMemory());
    const std::string raw="NAME\tIGNORED";
    for(std::size_t i=0;i<=raw.size();++i)
        mem.write8(0x7100+i,i==raw.size()?0:raw[i]);
    runToEnd(session);
    check(vm.variable("CONTROLERR")==0 && vm.variable("CONTROLHIT")==0,
          "PAT_FLNSET must stop at a control byte in guest DATA");
    check(session.videoState().legacyWritePage().indexedPixels.at(0)==5,
          "GG_LINE must use physical write page even after PIC(11)");
}

int main() {
    const auto root = fs::temp_directory_path() /
        ("pm2x-pattern-dispatch-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        fs::create_directories(root);
        std::ofstream(root / "LIBINDEX.DIR", std::ios::binary)
            << "OPENPT*A  a\r\nARCH*TEST a\r\n*         a\r\n";
        std::ofstream(root / "NAMEFILE.EMS", std::ios::binary);
        std::ofstream(root / "EMPTY.PT1", std::ios::binary);
        std::ofstream(root / "ENDONLY.PT1", std::ios::binary)
            << std::string(12, '\0');
        std::ofstream(root / "SHORT.PT1", std::ios::binary)
            << std::string(1, '\1');
        std::ofstream(root / "NAME.PT1", std::ios::binary)
            << record(1, 1, 1, std::string(4, '\1'));
        std::ofstream(root / "F1PT.GNX", std::ios::binary)
            << "PTBK(0)\r\nPTGT(0,0,1,1)\r\nFIRST=PM2_PT_CAPTURE_RECORD\r\n"
               "PTBK(25)\r\nSELECTERR=FLAGERROR\r\n"
               "PTX(0,0,0)\r\nLOOKERR=FLAGERROR\r\nHIT=PM2_PT_LAST_ERROR\r\n"
               "AFTERBANK=PM2_PTBK_BANK\r\n"
               "PTX(0,0,1)\r\nMISS=PM2_PT_LAST_ERROR\r\nMISSFLAG=FLAGERROR\r\n"
               "PTBK(0)\r\nPTLA(\"MISSING\")\r\nAPPERR=FLAGERROR\r\n"
               "PTX(0,0,0)\r\nAPPHIT=PM2_PT_LAST_ERROR\r\n"
               "PTLD(\"MISSING\")\r\nLOADERR=FLAGERROR\r\n"
               "PTX(0,0,0)\r\nCLEARED=PM2_PT_LAST_ERROR\r\n"
               "PTGT(0,0,1,1)\r\nFLAGERROR=0\r\n"
               "PTLA(\"EMPTY\")\r\nEMPTYERR=PM2_PT_LAST_ERROR\r\nEMPTYFLAG=FLAGERROR\r\n"
               "PTX(0,0,0)\r\nEMPTYHIT=PM2_PT_LAST_ERROR\r\n"
               "PTX(0,0,1)\r\nEMPTYSTOP=PM2_PT_LAST_ERROR\r\n"
               "PTLD(\"ENDONLY\")\r\nENDERR=PM2_PT_LAST_ERROR\r\nENDFLAG=FLAGERROR\r\n"
               "PTX(0,0,0)\r\nENDSTOP=PM2_PT_LAST_ERROR\r\n"
               "PTLA(\"SHORT\")\r\nSHORTERR=FLAGERROR\r\n"
               "FLAGERROR=0\r\nPTLD(\"NAME.PT1.BAK\")\r\n"
               "NAMEFLAG=FLAGERROR\r\nNAMEERR=PM2_PT_LAST_ERROR\r\n"
               "PTX(0,0,0)\r\nNAMEHIT=PM2_PT_LAST_ERROR\r\nRET\r\n";
        auto provider = pm2::ScriptProvider::open(root);
        pm2::Pc98ScriptSession session(provider);
        session.setInteractive(false);
        session.start("F1PT.GNX");
        runToEnd(session);
        const auto& vm = session.runtime();
        check(vm.variable("FIRST") == 0, "fixture did not create record zero");
        check(vm.variable("SELECTERR") == 0, "PTBK must defer bank validation");
        check(vm.variable("LOOKERR") == 121 && vm.variable("HIT") == 0,
              "invalid bank must signal 121 and read bank zero");
        check(vm.variable("AFTERBANK") == 25, "fallback changed the requested bank");
        check(vm.variable("MISS") == 1 && vm.variable("MISSFLAG") == 121,
              "end record must fail without changing the error flag");
        check(vm.variable("APPERR") == 120 && vm.variable("APPHIT") == 0,
              "missing PTLA input must preserve existing records");
        check(vm.variable("LOADERR") == 120 && vm.variable("CLEARED") == 1,
              "missing PTLD input must leave record zero cleared");
        check(vm.variable("EMPTYERR") == 0 && vm.variable("EMPTYFLAG") == 0 &&
              vm.variable("EMPTYHIT") == 0 && vm.variable("EMPTYSTOP") == 1,
              "empty PTLA must succeed without adding a record");
        check(vm.variable("ENDERR") == 0 && vm.variable("ENDFLAG") == 0 &&
              vm.variable("ENDSTOP") == 1,
              "terminal-only PTLD must succeed with an empty bank");
        check(vm.variable("SHORTERR") == 120, "truncated header must still fail");
        check(vm.variable("NAMEFLAG") == 0 && vm.variable("NAMEERR") == 0 &&
              vm.variable("NAMEHIT") == 0,
              "source filename parser must stop at the second extension dot");
        checkBoundedReads(root);
        checkEveryBankBoundary(root);
        checkCaptureRespectsSelectedBankCapacity(root);
        checkCaptureRejectsWrappedLength(root);
        checkEncodedLengthAfterRecordMoveAndRestore(root);
        checkPt1PlaneOrders(root);
        checkPt1VramByteRowSpill(root);
        checkCompressedOverlapColumnMask(root);
        checkPtmdOverlapTiming(root);
        checkPtmdOverlapPtfOffset(root);
        checkAppendedMaskPair(root);
        checkIndependentMaskPasses(root);
        checkNativePointerAndLineTarget(root);
        fs::remove_all(root);
        std::cout << "PASS bank fallback, load order, bounded loose reads, archive lookup and checkpoint restore\n";
    } catch (const std::exception& error) {
        fs::remove_all(root);
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
}
