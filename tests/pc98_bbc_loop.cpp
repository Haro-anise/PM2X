#include "pm2/pc98_script_session.hpp"
#include "pm2/script_provider.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace fs = std::filesystem;
int main() {
    auto root =
        fs::temp_directory_path() /
        ("pm2-loop-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        fs::create_directories(root);
        std::ofstream(root / "LIBINDEX.DIR", std::ios::binary) << "OPENPT*A  a\r\n*         a\r\n";
        std::ofstream(root / "NAMEFILE.EMS", std::ios::binary);
        auto run = [&](std::string script, auto check) {
            std::ofstream(root / "F1PT.GNX", std::ios::binary | std::ios::trunc)
                << script << "\r\nRET\r\n";
            auto p = pm2::ScriptProvider::open(root);
            pm2::Pc98ScriptSession s(p);
            s.setInteractive(false);
            s.start("F1PT.GNX");
            for (int i = 0; i < 5 && s.active(); ++i) {
                auto r = s.step(10000);
                if (r.reason == pm2::RuntimeResult::StopReason::UnsupportedStatement ||
                    r.reason == pm2::RuntimeResult::StopReason::NotCompiledLine)
                    throw std::runtime_error(r.detail);
            }
            if (s.active())
                throw std::runtime_error("did not finish");
            check(s.runtime());
        };
        auto ck = [](auto& v, const char* n, int expected) {
            if (v.variable(n) != expected)
                throw std::runtime_error(std::string(n) + " expected " + std::to_string(expected) +
                                         " got " + std::to_string(v.variable(n)));
        };
        run("N=3\r\n\tCNT++\r\nIF (1=1) LOOP N DONE=1", [&](auto& v) {
            ck(v, "N", 0);
            ck(v, "CNT", 3);
            ck(v, "DONE", 1);
        });
        run("N=3\r\n\tCNT++\r\nIF (1=0) LOOP N\r\nDONE=1", [&](auto& v) {
            ck(v, "N", 3);
            ck(v, "CNT", 1);
            ck(v, "DONE", 1);
        });
        run("N=0\r\n\tCNT++\r\nLOOP N\r\nDONE=1", [&](auto& v) {
            ck(v, "N", 0);
            ck(v, "CNT", 1);
            ck(v, "DONE", 1);
        });
        run("N=-32768\r\n\tCNT++\r\n\tIF (CNT=2) GOTO STOP\r\nLOOP N\r\n*STOP\r\nDONE=1",
            [&](auto& v) {
                ck(v, "N", 32767);
                ck(v, "DONE", 1);
            });
        run("N=1\r\n?(N=1) HIT=1\r\n?(N=0) HIT=2\r\n?(N=0)\r\n\tNEXTLINE=7\r\nIF N=1 SINGLE=9",
            [&](auto& v) {
                ck(v, "HIT", 1);
                ck(v, "NEXTLINE", 7);
                ck(v, "SINGLE", 9);
            });
        run("C1=-2                    \r\nC2=3                    \r\nC3=0                    "
            "\r\nIF (C1=-2) C3+=1                    \r\nIF (C1<0) C3+=1                    \r\nIF "
            "(C2>0) C3+=1                    \r\nIF (C1=<-2) C3+=1                    \r\nIF "
            "(C2=>3) C3+=1                    \r\nIF (C1!3) C3+=1                    \r\nIF "
            "(C1=C1) C3+=1                    \r\nIF (C1<C2) C3+=1                    \r\nIF "
            "(C2>C1) C3+=1                    \r\nIF (C1<=C1) C3+=1                    \r\nIF "
            "(C2>=C2) C3+=1                    \r\nIF (C1!C2) C3+=1                    \r\nIF (C1) "
            "C3+=1                    \r\nIF (C1=0)(C2=3) C3+=1                    \r\nIF (C1=0 "
            "C2=3) C3+=100                    \r\nIF (C1=0)(C2=0) C3+=100                    "
            "\r\nSCHED_SECTION[0]=-2                    \r\nIF (SCHED_SECTION[0]=C1) C3+=1         "
            "           \r\nIF (C2>SCHED_SECTION[0]) C3+=1                    \r\nIF "
            "(SCHED_SECTION[0]<SCHED_SECTION[0]) C3+=100",
            [&](auto& v) { ck(v, "C3", 16); });
        fs::remove_all(root);
        std::cout << "PASS inline LOOP true/false/zero/16-bit wrap; quick IF, bare predicate, all "
                     "14 IF tags and dimension comparisons\n";
        return 0;
    } catch (std::exception& e) {
        fs::remove_all(root);
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
