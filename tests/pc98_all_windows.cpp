// External Japanese retail and actual FONT.BMP; no assets embedded.
#include "pm2/pc98_script_session.hpp"
#include "pm2/pc98_text.hpp"
#include "pm2/script_provider.hpp"
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace fs = std::filesystem;
static void ck(bool b, const std::string& msg) {
    if (!b)
        throw std::runtime_error(msg);
}
// WIDTEXT.ASM WINDOW_STYLE and TEXT_STYLE entries, not the outdated comments.
struct Row {
    int x, y, w, h, bank, face, fx, fy, bx, by, fw, fh, handle, tx, ty, col, row, step;
};
static constexpr std::array<Row, 19> rows{{
    {4, 275, 39, 100, 1, 0, 39, 275, 38, 267, 14, 120, 1, 5, 283, 36, 4, 22},
    {18, 160, 31, 120, 1, 1, 4, 168, 3, 160, 14, 120, 2, 19, 168, 28, 5, 22},
    {31, 262, 31, 120, 2, 1, 64, 270, 63, 262, 14, 120, 3, 32, 270, 28, 5, 22},
    {0, 400, 80, 80, -1, 0, 0, 0, 0, 0, 1, 1, 4, 1, 406, 77, 4, 16},
    {44, 100, 31, 60, 3, 0, 1, 1, 1, 1, 1, 1, 5, 45, 108, 28, 2, 22},
    {46, 192, 31, 144, 6, 0, 1, 1, 1, 1, 1, 1, 5, 47, 200, 28, 6, 22},
    {4, 275, 28, 100, 1, 0, 39, 275, 38, 267, 14, 120, 1, 5, 283, 24, 4, 22},
    {44, 290, 34, 100, 12, 0, 1, 1, 1, 1, 14, 120, 3, 45, 298, 32, 4, 22},
    {31, 282, 17, 120, 7, 1, 50, 290, 49, 282, 14, 120, 6, 32, 290, 14, 4, 22},
    {4, 275, 39, 100, 8, 0, 39, 275, 38, 267, 14, 120, 1, 5, 283, 36, 4, 22},
    {31, 282, 31, 120, 2, 1, 64, 270, 63, 262, 14, 156, 3, 32, 290, 28, 5, 22},
    {28, 284, 24, 98, -1, 0, 0, 0, 0, 0, 0, 0, 1, 28, 286, 22, 4, 22},
    {18, 30, 31, 120, 19, 1, 4, 38, 3, 30, 14, 120, 1, 19, 38, 28, 5, 22},
    {18, 160, 31, 120, 20, 1, 4, 168, 3, 160, 14, 120, 2, 19, 168, 28, 5, 22},
    {31, 262, 31, 120, 21, 1, 64, 270, 63, 262, 14, 120, 3, 32, 270, 28, 5, 22},
    {28, 240, 34, 128, 11, 1, 14, 252, 12, 234, 16, 140, 1, 31, 252, 26, 5, 22},
    {28, 240, 34, 128, 12, 2, 63, 252, 61, 234, 16, 140, 2, 31, 252, 26, 5, 22},
    {28, 240, 34, 128, 8, 0, 1, 1, 1, 1, 10, 10, 3, 31, 252, 26, 5, 22},
    {28, 240, 45, 148, 2, 0, 1, 1, 1, 1, 10, 10, 3, 30, 248, 42, 6, 22},
}};
int main(int argc, char** argv) {
    if (argc != 3 || !fs::exists(argv[1]) || !fs::exists(argv[2])) {
        std::cout << "SKIP: Japanese retail data and font are required\n";
        return 77;
    }
    const auto root = fs::temp_directory_path() /
                      ("pm2-windows-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        fs::create_directories(root);
        for (auto& e : fs::directory_iterator(argv[1]))
            if (e.is_regular_file() && e.path().filename() != "F1PT.GNX")
                fs::create_symlink(fs::absolute(e.path()), root / e.path().filename());
        pm2::Pc98GlyphAtlas atlas;
        std::string err;
        ck(pm2::loadPc98JpnFontBmpFile(argv[2], atlas, err), err);
        auto a = atlas.glyphs.find(pm2::kPc98AnkGlyphBase + 65);
        ck(a != atlas.glyphs.end(), "actual font missing ANK A");
        ck(std::any_of(a->second.coverage.begin(), a->second.coverage.end(),
                       [](auto b) { return b != 0; }),
           "actual glyph blank");
        std::cout << "Actual atlas glyphs=" << atlas.glyphs.size() << '\n';
        const auto japanese = std::string("\x82\xa0\x82\xa2");
        std::vector<pm2::Pc98TextToken> glyphTokens;
        ck(pm2::decodePc98Text(japanese, glyphTokens, err), err);
        ck(glyphTokens.size() == 2, "Shift-JIS two-byte decode");
        for (auto g : glyphTokens) {
            auto it = atlas.glyphs.find(g.glyph);
            ck(it != atlas.glyphs.end(), "Shift-JIS glyph missing");
            ck(std::any_of(it->second.coverage.begin(), it->second.coverage.end(),
                           [](auto b) { return b != 0; }),
               "Shift-JIS glyph blank");
        }
        auto run = [&](const std::string& script, auto check) {
            std::ofstream(root / "F1PT.GNX", std::ios::binary | std::ios::trunc)
                << script << "\r\nRET\r\n";
            auto p = pm2::ScriptProvider::open(root);
            pm2::Pc98ScriptSession session(p);
            session.setPc98GlyphAtlas(&atlas);
            session.setInteractive(false);
            session.start("F1PT.GNX");
            for (int i = 0; session.active() && i < 25; ++i) {
                auto r = session.step(10000);
                if (r.reason == pm2::RuntimeResult::StopReason::UnsupportedStatement ||
                    r.reason == pm2::RuntimeResult::StopReason::NotCompiledLine)
                    throw std::runtime_error(r.detail);
            }
            ck(!session.active(), "fixture did not finish");
            check(session);
            return session.videoState().legacyWritePage();
        };
        auto nop = [](auto&) {};
        auto base = run("", [&](auto& ss) {
            auto& v = ss.runtime();
            for (int i = 1; i <= 19; ++i) {
                auto w = rows[i - 1];
                auto check = [&](const char* k, int expected) {
                    auto key = std::string("PM2_TX_") + k + "[" + std::to_string(i) + "]";
                    ck(v.variable(key) == expected, key + " expected " + std::to_string(expected) +
                                                        " got " + std::to_string(v.variable(key)));
                };
                check("X", w.x);
                check("Y", w.y);
                check("WIDTH", w.w);
                check("HEIGHT", w.h);
                check("BACKUP_BANK", w.bank);
                check("FACE_BACKUP", w.face);
                check("FACE_X", w.fx);
                check("FACE_Y", w.fy);
                check("FACE_BACKUP_X", w.bx);
                check("FACE_BACKUP_Y", w.by);
                check("FACE_WIDTH", w.fw);
                check("FACE_HEIGHT", w.fh);
                check("SCROLL_BASE_X", w.tx);
                check("SCROLL_BASE_Y", w.ty);
                check("COLUMNS", w.col);
                check("ROWS", w.row);
                check("LINE_STEP", w.step);
            }
        });
        std::cout << "PASS 19x17 ASM table fields\n";
        for (int handle = 1; handle <= 6; ++handle) {
            std::vector<int> ids;
            for (int i = 1; i <= 19; ++i)
                if (rows[i - 1].handle == handle)
                    ids.push_back(i);
            if (handle == 4)
                continue;
            auto first = std::to_string(ids.front()), last = std::to_string(ids.back());
            auto other = std::to_string(handle == 1 ? 2 : 1);
            run("TXSLCT(" + first + ")\r\nTXCLR\r\nTXLF\r\nTXSLCT(" + other +
                    ")\r\nOTHERROW=PM2_TX_TEXT_Y[" + other + "]-PM2_TX_SCROLL_BASE_Y[" + other +
                    "]\r\nTXSLCT(" + last + ")",
                [&](auto& ss) {
                    auto& v = ss.runtime();
                    ck(v.variable("OTHERROW") == 0, "distinct handle row contaminated");
                    ck(v.variable("PM2_TX_TEXT_Y[" + last + "]") ==
                           v.variable("PM2_TX_SCROLL_BASE_Y[" + last + "]") +
                               rows[ids.back() - 1].step,
                       "shared handle row lost");
                });
        }
        std::cout << "PASS five visible handle groups; WID4 debug skip\n";
        int deferred = 0, roundtrips = 0, roundtripMismatch = 0;
        for (int i = 1; i <= 19; ++i) {
            const auto n = std::to_string(i);
            const auto w = rows[i - 1];
            if (i != 4) {
                run("TXSLCT(" + n + ")\r\nTXLF\r\nTXLC(" + n + ",20,100,0)\r\nBEFORE_X=PM2_TX_X[" +
                        n + "]\r\nBEFORE_Y=PM2_TX_SCROLL_BASE_Y[" + n + "]\r\nTXSLCT(" + n + ")",
                    [&](auto& ss) {
                        auto& v = ss.runtime();
                        ck(v.variable("BEFORE_X") == w.x,
                           "loaded frame changed before TXSLCT WID" + n);
                        ck(v.variable("BEFORE_Y") == w.ty,
                           "loaded TALKER changed before TXSLCT WID" + n);
                        ck(v.variable("PM2_TX_X[" + n + "]") == 20, "frame not loaded WID" + n);
                        ck(v.variable("PM2_TX_SCROLL_BASE_Y[" + n + "]") ==
                               ((i >= 16 && i <= 18) ? 112 : 108),
                           "TALKER origin not loaded WID" + n);
                    });
                ++deferred;
            }
            auto frame = run("TXOPEN(" + n + ")", nop);
            const auto txt = "\r\nTXT(\"ABC" + japanese + "\")";
            auto open = run("TXOPEN(" + n + ")" + txt, nop);
            if (i != 4)
                ck(frame.indexedPixels != open.indexedPixels || frame.alpha != open.alpha,
                   "actual glyphs did not change pixels WID" + n);
            auto close = run("TXOPEN(" + n + ")" + txt + "\r\nTXCLOSE(" + n + ")", nop);
            bool eq = base.indexedPixels == close.indexedPixels && base.alpha == close.alpha;
            if (i == 4) {
                ck(eq, "PC98 WID4 must skip");
                std::cout << "PASS WID4 debug skip\n";
            } else if (i == 12) {
                ck(!eq, "WID12 intentionally has no backup");
                std::cout << "PASS WID12 no-backup\n";
            } else {
                if (eq)
                    ++roundtrips;
                else
                    ++roundtripMismatch;
                std::cout << (eq ? "PASS" : "DIFF") << " WID" << i << " open/close indexed+alpha\n";
            }
        }
        std::cout << "deferred=" << deferred << " exact_roundtrips=" << roundtrips
                  << " mismatch=" << roundtripMismatch << '\n';
        fs::remove_all(root);
        return roundtripMismatch ? 1 : 0;
    } catch (std::exception& e) {
        std::error_code ec;
        fs::remove_all(root, ec);
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
