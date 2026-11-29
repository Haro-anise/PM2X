#include "pm2/musha_collision.hpp"

#include "pm2/error.hpp"

#include <cstddef>
#include <cstdint>

namespace pm2 {
namespace {

std::size_t cellIndex(const MushaMapResources& resources, int x, int y) {
    if (x < 0 || y < 0 || x >= resources.descriptor.width ||
        y >= resources.descriptor.height) {
        throw Error("Musha collision coordinate outside map");
    }
    return static_cast<std::size_t>(y) * resources.descriptor.width + x;
}

bool waterWord(MushaMapId map, std::uint16_t word) {
    const auto low = static_cast<std::uint16_t>(word & 0x007fU);
    switch (map) {
    case MushaMapId::E0:
        return (word & 0x0380U) == 0x0180U &&
               (low == 0x00U || low == 0x01U || low == 0x10U || low == 0x11U ||
                low == 0x40U || low == 0x41U || low == 0x50U || low == 0x51U);
    case MushaMapId::S0:
        // CHECK_SOUTH_EF masks the word then compares it with the literal
        // unshifted immediates 06h/11h/16h/21h/26h. Preserve those unsigned
        // word comparisons: retail words with a nonzero high bank fall
        // through to the chip-band test rather than being rejected wholesale.
        {
        const auto high = static_cast<std::uint16_t>(word & 0xfc00U);
        if (high != 0U) {
            if (high < 0x0006U) return false;
            if (high >= 0x0011U && high < 0x0016U) return false;
            if (high >= 0x0021U && high < 0x0026U) return false;
        }
        if ((word & 0x0380U) == 0x0100U) {
            return low == 0x78U || low == 0x7dU;
        }
        if ((word & 0x0380U) == 0x0300U) {
            return low < 0x04U ||
                   (low >= 0x10U && low < 0x14U) ||
                   (low >= 0x1eU && low < 0x20U) ||
                   (low >= 0x40U && low < 0x44U) ||
                   (low >= 0x50U && low < 0x54U) ||
                   (low >= 0x5eU && low < 0x60U);
        }
        return false;
        }
    case MushaMapId::N2: {
        const auto high = static_cast<std::uint16_t>(word & 0xfc00U);
        if ((high >= 0x2000U && high < 0x4000U) ||
            (high >= 0x6000U && high < 0x8000U)) {
            return true;
        }
        const auto band = static_cast<std::uint16_t>(word & 0x0380U);
        if (band == 0x0180U) return low >= 0x70U && low < 0x75U;
        if (band == 0x0080U) {
            return low == 0x6dU || (low >= 0x12U && low < 0x1eU);
        }
        return false;
    }
    case MushaMapId::W0:
    case MushaMapId::N1:
    case MushaMapId::N3:
        return false;
    }
    return false;
}

MushaDirection directionFor(int dx, int dy) {
    if (dy < 0) return MushaDirection::Back;
    if (dy > 0) return MushaDirection::Front;
    if (dx < 0) return MushaDirection::Left;
    if (dx > 0) return MushaDirection::Right;
    return MushaDirection::Front;
}

} // namespace

MushaCollisionResult MushaCollision::evaluate(const MushaMapResources& resources,
                                              const MushaFieldState& state,
                                              int requested_dx,
                                              int requested_dy,
                                              int last_direction_x,
                                              int last_direction_y,
                                              bool adjust_blocked_direction) const {
    if ((requested_dx == 0 && requested_dy == 0) ||
        requested_dx < -1 || requested_dx > 1 ||
        requested_dy < -1 || requested_dy > 1 ||
        last_direction_x < -1 || last_direction_x > 1 ||
        last_direction_y < -1 || last_direction_y > 1) {
        throw Error("Musha movement must be one step per axis");
    }

    auto dx = requested_dx;
    auto dy = requested_dy;
    const auto originX = state.map_x + state.girl_x;
    const auto originY = state.map_y + state.girl_y;
    auto targetX = originX + dx;
    auto targetY = originY + dy;

    const auto atrAt = [&](int x, int y) -> std::uint8_t {
        if (x < 0 || y < 0 || x >= resources.descriptor.width ||
            y >= resources.descriptor.height) {
            return 0;
        }
        return resources.attributes[cellIndex(resources, x, y)];
    };

    // GET_ATTR in VIEWMAP.ASM adds GIRL_HIGHT-1 (2) to the supplied base
    // coordinate before reading the attribute buffer.
    const auto sourceGetAttr = [&](int x, int baseY) -> std::uint8_t {
        return atrAt(x, baseY + 2);
    };

    // DIR_AJAST keeps a clear two-cell destination unchanged. If either
    // daughter-foot cell is blocked, it searches around the blocking edge
    // before MAP_LOC_AJAST/MAP_LOC_CHECK apply the adjusted one-step vector.
    const bool leftBlocked = sourceGetAttr(targetX, targetY) == 0;
    const bool rightBlocked = sourceGetAttr(targetX + 1, targetY) == 0;
    if ((leftBlocked || rightBlocked) && adjust_blocked_direction) {
        auto searchX = targetX;
        const auto searchY = targetY;
        if (dx > 0) ++searchX;

        bool validateAdjustedDirection = false;
        if (dx != 0 && dy == 0) {
            int distance = 1;
            while (distance <= 12) {
                const auto above = sourceGetAttr(searchX, originY - distance);
                const auto below = sourceGetAttr(searchX, originY + distance);
                if (above == 0 && below == 0) {
                    if (distance == 12) break;
                    dx = 0;
                    ++distance;
                    continue;
                }
                if (above == 0) dy = 1;
                else if (below == 0) dy = -1;
                else dy = last_direction_y;
                validateAdjustedDirection = true;
                break;
            }
        } else if (dx == 0 && dy != 0) {
            int distance = 1;
            while (distance <= 12) {
                const auto left = sourceGetAttr(originX - distance + 1,
                                                searchY);
                const auto right = sourceGetAttr(originX + distance,
                                                 searchY);
                if (right == 0) {
                    if (left == 0) {
                        if (distance == 12) break;
                        dy = 0;
                        ++distance;
                        continue;
                    }
                    dx = -1;
                } else if (left == 0) {
                    dx = 1;
                } else {
                    dx = last_direction_x;
                }
                validateAdjustedDirection = true;
                break;
            }
        } else if (dx != 0 && dy != 0) {
            if (sourceGetAttr(searchX, originY) != 0) {
                dy = 0;
            } else if (sourceGetAttr(originX, searchY) != 0) {
                dx = 0;
            } else {
                dx = 0;
                dy = 0;
            }
            validateAdjustedDirection = dx != 0 || dy != 0;
        }

        if (validateAdjustedDirection) {
            auto checkX = originX + dx;
            if (dx > 0) ++checkX;
            const auto checkY = originY + dy;
            if (sourceGetAttr(checkX, checkY) == 0) {
                dx = 0;
                dy = 0;
            }
        }

        if (dx == 0 && dy == 0) {
            return {false, false, 0, 0, state.pgrand, state.direction};
        }
        targetX = originX + dx;
        targetY = originY + dy;
    }

    auto leftAtr = atrAt(targetX, targetY + 2);
    auto rightAtr = atrAt(targetX + 1, targetY + 2);
    if (leftAtr == 0 || rightAtr == 0) {
        return {false, false, dx, dy, state.pgrand, directionFor(dx, dy)};
    }

    // VIEW_DRAW runs PUT_VIEW_GET from MAP_LOC_Y before GRAND_LEVEL_AJAST.
    // GIRL_LOC_OFST then indexes PUT_VIEW_TBL at local GIRL_LOC_Y plus
    // GIRL_HIGHT-2 and GRAND_LEVEL, followed by two complete view rows.
    // Since staged row zero maps to MAP_LOC_Y, the corresponding post-move
    // world row is targetY + (3-2) + prior GRAND_LEVEL + 2.
    constexpr int sourceGirlHeight = 3;
    constexpr int sourceViewRowsBeforeGround = 2;
    const auto groundY = targetY + (sourceGirlHeight - 2) + state.pgrand +
                         sourceViewRowsBeforeGround;
    // North2 is MAP_DIRECTION=5. VIEW_DRAW deliberately skips
    // GRAND_LEVEL_AJAST there, so movement must carry forward the value set
    // by the source's explicit field effects instead of deriving it from water.
    int pgrand = state.pgrand;
    if (state.map != MushaMapId::N2) {
        pgrand = 0;
        if (groundY >= 0 && groundY < resources.descriptor.height &&
            targetX >= 0 && targetX + 1 < resources.descriptor.width) {
            const auto leftWord = resources.map_words[
                cellIndex(resources, targetX, groundY)];
            const auto rightWord = resources.map_words[
                cellIndex(resources, targetX + 1, groundY)];
            pgrand = waterWord(state.map, leftWord) &&
                             waterWord(state.map, rightWord)
                         ? -1
                         : 0;
        }
    }

    return {true,
            // MAP_MOVE branches on CHKATTRCODE1, the first foot attribute;
            // CHKATTRCODE2 is checked only for blocked-cell rollback.
            leftAtr == 7,
            dx,
            dy,
            pgrand,
            directionFor(dx, dy)};
}

} // namespace pm2
