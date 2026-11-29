#include "pm2/pc98_pattern_bank.hpp"

#include "pm2/error.hpp"

#include <limits>
#include <utility>

namespace pm2 {

void Pc98PatternBankStore::selectBank(std::uint16_t bank) {
    activeBank_ = bank;
    hasActiveBank_ = true;
    if (!banks_.contains(bank)) {
        auto initial = std::make_shared<Pc98PatternBankRevision>();
        initial->bank = bank;
        banks_.emplace(bank, std::move(initial));
    }
}

std::uint16_t Pc98PatternBankStore::activeBank() const {
    if (!hasActiveBank_) throw Error("PC-98 pattern bank has not been selected");
    return activeBank_;
}

std::shared_ptr<const Pc98PatternBankRevision>
Pc98PatternBankStore::activeRevision() const {
    (void)activeBank();
    return banks_.at(activeBank_);
}

std::uint64_t Pc98PatternBankStore::activeGeneration() const {
    return activeRevision()->generation;
}

std::size_t Pc98PatternBankStore::activeRecordCount() const {
    return activeRevision()->records.size();
}

std::uint64_t Pc98PatternBankStore::nextGeneration(std::uint64_t generation) {
    if (generation == std::numeric_limits<std::uint64_t>::max()) {
        throw Error("PC-98 pattern bank generation exhausted");
    }
    return generation + 1U;
}

void Pc98PatternBankStore::clearActive() {
    auto next = std::make_shared<Pc98PatternBankRevision>();
    const auto previous = activeRevision();
    next->bank = previous->bank;
    next->generation = nextGeneration(previous->generation);
    banks_[activeBank_] = std::move(next);
}

void Pc98PatternBankStore::appendActive(const Pt1Part& part) {
    appendActive(std::span<const Pt1Part>(&part, 1U));
}

void Pc98PatternBankStore::appendActive(std::span<const Pt1Part> parts) {
    if (parts.empty()) return;
    const auto previous = activeRevision();
    if (parts.size() > previous->records.max_size() - previous->records.size()) {
        throw Error("PC-98 pattern bank record count is too large");
    }
    auto next = std::make_shared<Pc98PatternBankRevision>(*previous);
    next->generation = nextGeneration(previous->generation);
    next->records.reserve(previous->records.size() + parts.size());
    for (const auto& part : parts) {
        next->records.push_back(std::make_shared<const Pt1Part>(part));
    }
    banks_[activeBank_] = std::move(next);
}

Pc98PatternRef Pc98PatternBankStore::resolveActive(std::size_t record) const {
    return resolve(activeBank(), record);
}

Pc98PatternRef Pc98PatternBankStore::resolve(std::uint16_t bank,
                                              std::size_t record) const {
    const auto found = banks_.find(bank);
    if (found == banks_.end()) {
        throw Error("PC-98 pattern bank does not exist");
    }
    const auto& revision = found->second;
    if (record >= revision->records.size()) {
        throw Error("PC-98 pattern record is outside the bank revision");
    }
    return Pc98PatternRef(revision, record);
}

} // namespace pm2
