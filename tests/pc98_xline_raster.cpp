#include "pm2/pc98_xline.hpp"
#include <vector>
#include <iostream>
#include <stdexcept>

static void check(int x1, int y1, int x2, int y2,
                  const std::vector<unsigned>& expected) {
    std::vector<unsigned> actual;
    pm2::pc98SourceXline(x1, y1, x2, y2,
        [&](std::uint16_t offset, unsigned bit) {
            actual.push_back(offset * 8U + bit);
        });
    if (actual != expected) throw std::runtime_error("XLINE raster mismatch");
}

int main() {
    try {
        // Hand-traced XLINE_Y_LOOP, including SUB's zero/borrow branches.
        check(10,10,13,14,{6410,7050,7691,8332,8973});
        check(13,14,10,10,{8973,8333,7692,7051,6410});
        check(10,10,14,13,{6410,6411,7052,7693,8334});
        check(14,13,10,10,{8334,8333,7692,7051,6410});
        check(638,10,644,10,{7038,7039,7040,7041,7042,7043,7044});
        check(640,65535,642,65535,{0,1,2});
        check(20,20,20,20,{12820});
        check(20,20,20,22,{12820,13460,14100});
        std::cout << "PASS source XLINE ties, reverse runs, axes, VRAM spill/wrap\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
