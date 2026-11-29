#pragma once

#include <cstdint>

namespace pm2 {

enum class HostScreenOwner {
    Shell,
    Retail,
    MushaField,
    Battle,
    Modal,
};

enum class HostScreenModal {
    None,
    SaveLoad,
};

struct HostScreenContext {
    HostScreenOwner baseOwner{HostScreenOwner::Shell};
    HostScreenOwner battleReturnOwner{HostScreenOwner::Retail};
    HostScreenModal modal{HostScreenModal::None};
    std::uint64_t generation{};

    [[nodiscard]] HostScreenOwner owner() const noexcept {
        return modal == HostScreenModal::None ? baseOwner : HostScreenOwner::Modal;
    }

    [[nodiscard]] bool ownsRetail() const noexcept {
        return modal == HostScreenModal::None && ownsRetailRuntime();
    }

    // SaveLoad is drawn by the source script and still needs its timers.
    [[nodiscard]] bool ownsRetailRuntime() const noexcept {
        return baseOwner == HostScreenOwner::Retail ||
               baseOwner == HostScreenOwner::MushaField ||
               baseOwner == HostScreenOwner::Battle;
    }

    void beginRetailSession() noexcept {
        if (baseOwner == HostScreenOwner::Shell ||
            baseOwner == HostScreenOwner::Retail) {
            baseOwner = HostScreenOwner::Retail;
        }
    }

    bool enterMushaField() noexcept {
        if (baseOwner != HostScreenOwner::Retail &&
            baseOwner != HostScreenOwner::MushaField) {
            return false;
        }
        baseOwner = HostScreenOwner::MushaField;
        return true;
    }

    bool returnToRetail() noexcept {
        if (baseOwner != HostScreenOwner::MushaField) return false;
        baseOwner = HostScreenOwner::Retail;
        return true;
    }

    bool enterBattle() noexcept {
        if (baseOwner != HostScreenOwner::Retail &&
            baseOwner != HostScreenOwner::MushaField) {
            return false;
        }
        battleReturnOwner = baseOwner;
        baseOwner = HostScreenOwner::Battle;
        return true;
    }

    bool returnFromBattle() noexcept {
        if (baseOwner != HostScreenOwner::Battle) return false;
        baseOwner = battleReturnOwner == HostScreenOwner::MushaField
                        ? HostScreenOwner::MushaField
                        : HostScreenOwner::Retail;
        battleReturnOwner = HostScreenOwner::Retail;
        return true;
    }

    bool returnFromBattleToRetail() noexcept {
        if (baseOwner != HostScreenOwner::Battle) return false;
        baseOwner = HostScreenOwner::Retail;
        battleReturnOwner = HostScreenOwner::Retail;
        return true;
    }

    void returnToShell() noexcept {
        baseOwner = HostScreenOwner::Shell;
        battleReturnOwner = HostScreenOwner::Retail;
    }

    void openModal(HostScreenModal nextModal) noexcept {
        modal = nextModal;
    }

    void closeModal() noexcept {
        modal = HostScreenModal::None;
    }

    void hardBoundary(HostScreenOwner nextBase) noexcept {
        baseOwner = nextBase == HostScreenOwner::Modal ? HostScreenOwner::Shell : nextBase;
        battleReturnOwner = HostScreenOwner::Retail;
        modal = HostScreenModal::None;
        ++generation;
    }
};

} // namespace pm2
