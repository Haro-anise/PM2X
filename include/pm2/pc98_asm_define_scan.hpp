#pragma once
#include "pm2/pc98_asm_string_literal.hpp"
#include "pm2/pmbasic_guest_memory.hpp"
#include <algorithm>
#include <stdexcept>
#include <cstdint>
#include <string>
#include <string_view>

namespace pm2::asm98 {
// BBASYS: BBSTRSYMBGET, BBCMDGNM, BBVALUE_GET and BBCMDSTR.
// Unlike the BBCOMPIL expression grammar, BBDEFINE consumes prefixes.
class DefinitionScan {
    std::string_view text_;
    std::size_t pos_{};
    PmBasicGuestMemory* data_{};
    static char upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }
    void store(PmGuestAddress address, std::string_view bytes, std::size_t capacity) {
        if (bytes.size() >= capacity || static_cast<std::size_t>(address) + bytes.size() + 1 > PmBasicGuestMemory::kByteSize)
            throw std::out_of_range("PC-98 symbol scratch write exceeds virtual aperture");
        for (std::size_t i = 0; i < bytes.size(); ++i)
            data_->write8(static_cast<PmGuestAddress>(address + i), static_cast<std::uint8_t>(bytes[i]));
        data_->write8(static_cast<PmGuestAddress>(address + bytes.size()), 0);
    }
    void commandWord(std::string_view bytes) {
        if (!data_) return;
        // Original unbounded loop spills beyond CMDWRD for >=10 bytes.
        // Preserve the known 10-byte footprint, not unknown adjacent DATA.
        const auto n = std::min<std::size_t>(bytes.size(), kPc98CommandWordCapacity);
        for (std::size_t i = 0; i < n; ++i)
            data_->write8(static_cast<PmGuestAddress>(kPc98CommandWordAddress + i), static_cast<std::uint8_t>(bytes[i]));
        if (n < kPc98CommandWordCapacity)
            data_->write8(static_cast<PmGuestAddress>(kPc98CommandWordAddress + n), 0);
    }
public:
    explicit DefinitionScan(std::string_view text, PmBasicGuestMemory* data = nullptr) : text_(text), data_(data) {}
    char peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }
    bool take(char ch) { if (peek() != ch || pos_ == text_.size()) return false; ++pos_; return true; }
    void blanks() { while (peek() == ' ' || peek() == '\t') ++pos_; }
    std::size_t position() const { return pos_; }
    std::string symbol(bool resetLength = true) {
        std::string result;
        if (data_ && resetLength) data_->write16(kPc98StrSymbolLengthWord, 0);
        const auto maximum = data_ ? data_->read16(kPc98StrSymbolMaximumWord) : 32U;
        while (result.size() < maximum) {
            auto ch = peek();
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                  (ch >= '0' && ch <= '9') || ch == '_' || ch == '$' ||
                  (result.empty() && (ch == '+' || ch == '-')))) break;
            ++pos_;
            result.push_back(ch);
        }
        if (data_) {
            const auto address = data_->read16(kPc98StrSymbolPointerWord);
            store(address, result, kPc98SymbolScratchCapacity);
            data_->write16(kPc98StrSymbolLengthWord, static_cast<std::uint16_t>(result.size()));
            // BBSYMBGET calls c_STRCAPS only after recording STRSYMLEN.
            for (std::size_t i = 0; i < result.size(); ++i)
                data_->write8(static_cast<PmGuestAddress>(address + i), static_cast<std::uint8_t>(upper(result[i])));
        }
        for (auto& ch : result) ch = upper(ch);
        return result;
    }
    std::string declarationSymbol() {
        auto result = symbol();
        if (data_) {
            // BBDEFINE copies STRSYMLEN bytes + EOS to DEFSYMBOL, without
            // checking DEFSYMMAX or clearing the remaining DEFSSS bytes.
            data_->write16(kPc98DefSymbolLengthWord, static_cast<std::uint16_t>(result.size()));
            store(data_->read16(kPc98DefSymbolPointerWord), result, kPc98SymbolScratchCapacity);
        }
        return result;
    }
    template<class Lookup> std::uint16_t value(Lookup lookup) {
        // A sign alone is a successful numeric token, returning zero.
        const auto start = pos_;
        bool negative = false, any = false;
        if (peek() == '+' || peek() == '-') { negative = peek() == '-'; ++pos_; any = true; }
        std::uint16_t bits = 0;
        while (peek() >= '0' && peek() <= '9') {
            any = true;
            bits = static_cast<std::uint16_t>(bits * 10U + (peek() - '0'));
            ++pos_;
        }
        commandWord(text_.substr(start, pos_ - start));
        if (any) return negative ? static_cast<std::uint16_t>(0U - bits) : bits;
        const auto name = symbol();
        return name.empty() ? 0 : lookup(name);
    }
    bool quoted() const { return peek() == '"' || peek() == '\''; }
    std::string literal() {
        const auto delimiter = peek();
        ++pos_;
        std::string result;
        while (pos_ < text_.size()) {
            const auto ch = peek();
            if (ch == delimiter) { ++pos_; break; }
            if (ch == '\r' || ch == '\n' || ch == '\0') break;
            ++pos_;
            result.push_back(ch);
            if (bbsjisLead(static_cast<std::uint8_t>(ch)) && pos_ < text_.size())
                result.push_back(text_[pos_++]);
        }
        return result;
    }
};
} // namespace pm2::asm98
