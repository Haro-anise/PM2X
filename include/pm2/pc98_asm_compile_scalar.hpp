#pragma once
#include "pm2/pc98_asm_define_scan.hpp"
#include "pm2/pc98_asm_symbol_catalog.hpp"
#include <optional>
#include <vector>

namespace pm2::asm98 {
// BBCOMPIL 1946–2318, 3398–3411; BBASYS BBNUMBER 605–632.
// Pure translation of the supported complete scalar line only. Addresses
// come from the caller's virtual DATA map, never guessed retail offsets.
struct ScalarEncoding {
    enum class Status { Unsupported, Complete, CodeOperand } status{};
    std::vector<std::uint8_t> bytes;
    std::size_t consumed{};
    std::optional<std::uint16_t> symbolOffset;
    std::optional<std::uint16_t> sourceSymbolOffset;
    std::optional<std::uint16_t> dimensionIndexAddress;
    std::uint16_t dimensionByteOffset{};
};
inline std::optional<std::uint16_t> calcImmediate(std::string_view name) {
    bool negative = false;
    if (!name.empty() && (name.front() == '+' || name.front() == '-')) {
        negative = name.front() == '-'; name.remove_prefix(1);
    }
    if (name.empty()) return std::nullopt;
    std::uint16_t value = 0;
    for (auto c : name) {
        if (c < '0' || c > '9') return std::nullopt;
        value = static_cast<std::uint16_t>(value*10U + (c-'0'));
    }
    return negative ? static_cast<std::uint16_t>(0U-value) : value;
}

template<class ResolveData>
ScalarEncoding encodeScalarLine(std::string_view body, ResolveData resolveData) {
    DefinitionScan scan(body);
    scan.blanks();
    struct WordOperand {
        std::uint16_t address;
        std::optional<std::uint16_t> indexAddress;
    };
    ScalarEncoding result;
    // BBSTRDIM_GET consumes one numeric prefix or one DATA symbol. A
    // constant folds into the WORD offset; a variable is read at runtime.
    const auto readWord = [&](std::uint16_t address) -> std::optional<WordOperand> {
        result.symbolOffset = address;
        result.dimensionByteOffset = 0;
        result.dimensionIndexAddress.reset();
        scan.blanks();
        if (!scan.take('[') || scan.take(']'))
            return WordOperand{address, std::nullopt};
        scan.blanks();
        const auto index = scan.symbol();
        scan.blanks();
        if (!scan.take(']')) return std::nullopt;
        if (const auto value = calcImmediate(index)) {
            const auto offset = static_cast<std::uint16_t>(*value * 2U);
            result.dimensionByteOffset = offset;
            return WordOperand{static_cast<std::uint16_t>(address + offset), std::nullopt};
        }
        if (const auto indexAddress = resolveData(index)) {
            result.sourceSymbolOffset = indexAddress;
            result.dimensionIndexAddress = indexAddress;
            return WordOperand{address, indexAddress};
        }
        return std::nullopt;
    };
    const auto dest = scan.symbol();
    const auto address = resolveData(dest);
    if (!address) return {};
    const auto destination = readWord(*address);
    if (!destination) return {};
    scan.blanks();
    const auto op = scan.peek();
    if (op == '\0' || !scan.take(op)) return {};
    const auto emitWord = [&](std::uint16_t word) {
        result.bytes.push_back(static_cast<std::uint8_t>(word));
        result.bytes.push_back(static_cast<std::uint8_t>(word >> 8));
    };
    const auto emit = [&](std::uint8_t tag, std::uint16_t word) {
        result.bytes.push_back(tag);
        emitWord(word);
    };
    const auto emitMemory = [&](std::uint8_t tag, const WordOperand& operand) {
        if (operand.indexAddress) result.bytes.push_back(0x0c);
        emit(tag, operand.address);
        if (operand.indexAddress) emitWord(*operand.indexAddress);
    };
    const auto finish = [&]() -> ScalarEncoding {
        scan.blanks();
        if (scan.position()!=body.size()) return {};
        result.consumed=scan.position();
        result.status=ScalarEncoding::Status::Complete;
        return result;
    };
    if ((op=='+' || op=='-') && scan.take(op)) {
        emitMemory(op == '+' ? 0x06 : 0x07, *destination);
        return finish();
    }
    constexpr std::string_view operations="=+-*/";
    constexpr std::uint8_t immTags[]{0x1f,0x16,0x18,0x1d,0x1e};
    auto index=operations.find(op);
    if (index==std::string_view::npos) return {};
    if (op!='=') {
        if (!scan.take('=')) return {};
        emitMemory(0x01, *destination); // compound assignment loads old destination
    }
    bool codeOperand=false;
    for (;;) {
        scan.blanks();
        const auto operand=scan.symbol();
        if (operand.empty()) return {};
        if (const auto immediate=calcImmediate(operand)) emit(immTags[index],*immediate);
        else if (const auto* record=findSourceSymbol(operand);
                 record && record->segment!=SourceSegment::Data) codeOperand=true;
        else if (const auto word = resolveData(operand)) {
            const auto source = readWord(*word);
            if (!source) return {};
            emitMemory(static_cast<std::uint8_t>(index + 1), *source);
        } else return {}; // unknown/unmapped/host extension: no speculative encoding
        scan.blanks();
        if (scan.position()==body.size()) break;
        // Assignment '=' inside the RHS is an unsupported IR mismatch;
        // leave this out until the original accumulator execution is wired.
        index=operations.find(scan.peek());
        if (index==std::string_view::npos || index==0) return {};
        scan.take(scan.peek());
    }
    if (codeOperand) {
        result.status = ScalarEncoding::Status::CodeOperand;
        result.bytes.clear();
        result.consumed = scan.position();
        return result;
    }
    emitMemory(0x17, *destination);
    return finish();
}
} // namespace pm2::asm98
