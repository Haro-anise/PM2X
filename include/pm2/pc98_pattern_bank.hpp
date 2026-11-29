#pragma once

#include "pm2/pt1.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace pm2 {

// Immutable snapshot of a selected PC-98 pattern bank. Records are shared
// between revisions because append/reset never edits an earlier Pt1Part.
struct Pc98PatternBankRevision {
    std::uint16_t bank{};
    std::uint64_t generation{};
    std::vector<std::shared_ptr<const Pt1Part>> records;
};

class Pc98PatternRef {
public:
    std::uint16_t bank() const noexcept { return revision_->bank; }
    std::uint64_t generation() const noexcept { return revision_->generation; }
    std::size_t record() const noexcept { return record_; }
    const Pt1Part& part() const noexcept { return *revision_->records[record_]; }

private:
    friend class Pc98PatternBankStore;
    Pc98PatternRef(std::shared_ptr<const Pc98PatternBankRevision> revision,
                   std::size_t record) noexcept
        : revision_(std::move(revision)), record_(record) {}

    std::shared_ptr<const Pc98PatternBankRevision> revision_;
    std::size_t record_{};
};

// CPU-side model for PTLD/PTLDA bank lifetime. PTLD is expressed by
// clearActive() followed by appendActive(); PTLDA is appendActive() alone.
// Existing refs own the exact immutable revision they resolved against.
class Pc98PatternBankStore {
public:
    void selectBank(std::uint16_t bank);
    std::uint16_t activeBank() const;
    std::uint64_t activeGeneration() const;
    std::size_t activeRecordCount() const;

    void clearActive();
    void appendActive(const Pt1Part& part);
    void appendActive(std::span<const Pt1Part> parts);

    Pc98PatternRef resolveActive(std::size_t record) const;
    Pc98PatternRef resolve(std::uint16_t bank, std::size_t record) const;

private:
    std::shared_ptr<const Pc98PatternBankRevision> activeRevision() const;
    static std::uint64_t nextGeneration(std::uint64_t generation);

    std::map<std::uint16_t,
             std::shared_ptr<const Pc98PatternBankRevision>> banks_;
    std::uint16_t activeBank_{};
    bool hasActiveBank_{};
};

} // namespace pm2
