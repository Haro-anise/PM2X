#include "pm2/pmbasic_guest_memory.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace pm2 {
namespace {

void requireSpan(std::uint32_t address, std::size_t length,
                 const char* operation) {
    if (length > PmBasicGuestMemory::kByteSize ||
        static_cast<std::size_t>(address) + length >
            PmBasicGuestMemory::kByteSize) {
        throw std::out_of_range(std::string(operation) +
                                " exceeds the 64 KiB guest DATA image");
    }
}

} // namespace

std::uint8_t PmBasicGuestMemory::read8(PmGuestAddress address) const {
    return bytes_[address];
}

void PmBasicGuestMemory::write8(PmGuestAddress address, std::uint8_t value) {
    bytes_[address] = value;
}

std::uint16_t PmBasicGuestMemory::read16(PmGuestAddress address) const {
    requireSpan(address, 2, "WORD read");
    const auto low = static_cast<std::uint16_t>(bytes_[address]);
    const auto high = static_cast<std::uint16_t>(bytes_[address + 1U]);
    return static_cast<std::uint16_t>(low | static_cast<std::uint16_t>(high << 8U));
}

void PmBasicGuestMemory::write16(PmGuestAddress address,
                                 std::uint16_t value) {
    requireSpan(address, 2, "WORD write");
    bytes_[address] = static_cast<std::uint8_t>(value & 0xffU);
    bytes_[address + 1U] = static_cast<std::uint8_t>(value >> 8U);
}

std::string PmBasicGuestMemory::normalize(std::string_view name) {
    if (name.empty()) {
        throw std::invalid_argument("guest symbol name is empty");
    }
    std::string result;
    result.reserve(name.size());
    for (const auto character : name) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte >= 'a' && byte <= 'z') {
            result.push_back(static_cast<char>(byte - 'a' + 'A'));
        } else {
            result.push_back(character);
        }
    }
    return result;
}

void PmBasicGuestMemory::registerWords(std::string name,
                                       PmGuestAddress address,
                                       std::uint16_t count,
                                       PmGuestLifetime lifetime) {
    // DEF_ALLOC publishes a local address even for a zero-WORD reservation.
    // Such a symbol may alias the next allocation, but is not a global span.
    if (count == 0 && (lifetime != PmGuestLifetime::LoadLocal ||
        address < kPc98UserAreaAddress ||
        address > kPc98UserAreaAddress + kPc98UserAreaCapacity)) {
        throw std::invalid_argument("invalid zero-WORD guest symbol");
    }
    const auto key = normalize(name);
    const auto byteCount = static_cast<std::size_t>(count) * 2U;
    requireSpan(address, byteCount, "guest symbol");

    const Symbol candidate{address, count, lifetime, false, {}, 0};
    if (const auto found = symbols_.find(key); found != symbols_.end()) {
        if (found->second.address == candidate.address &&
            found->second.count == candidate.count &&
            found->second.lifetime == candidate.lifetime) {
            return;
        }
        throw std::invalid_argument("guest symbol was registered inconsistently: " +
                                    key);
    }

    const auto begin = static_cast<std::size_t>(address);
    const auto end = begin + byteCount;
    for (const auto& [otherName, other] : symbols_) {
        const auto otherBegin = static_cast<std::size_t>(other.address);
        const auto otherEnd = otherBegin +
                              static_cast<std::size_t>(other.count) * 2U;
        const bool overlaps = count != 0 && other.count != 0 &&
                              begin < otherEnd && otherBegin < end;
        if (!overlaps) continue;

        const bool exactAlias = begin == otherBegin && end == otherEnd &&
                                lifetime == other.lifetime;
        if (!exactAlias) {
            throw std::invalid_argument("guest symbols overlap: " + key +
                                        " and " + otherName);
        }
    }
    symbols_.emplace(key, candidate);
}

void PmBasicGuestMemory::registerWordsTailAlias(
    std::string_view name, std::string_view tailAlias,
    std::uint16_t tailAliasCount) {
    const auto key = normalize(name);
    const auto aliasKey = normalize(tailAlias);
    const auto found = symbols_.find(key);
    const auto alias = symbols_.find(aliasKey);
    if (found == symbols_.end()) {
        throw std::out_of_range("unregistered guest symbol: " + key);
    }
    if (alias == symbols_.end()) {
        throw std::out_of_range("unregistered guest tail alias: " + aliasKey);
    }
    if (key == aliasKey || tailAliasCount == 0 ||
        tailAliasCount > alias->second.count) {
        throw std::invalid_argument("invalid guest symbol tail alias: " + key);
    }

    const auto declaredEnd = static_cast<std::uint32_t>(found->second.address) +
                             static_cast<std::uint32_t>(found->second.count) * 2U;
    if (declaredEnd != alias->second.address ||
        found->second.lifetime != alias->second.lifetime) {
        throw std::invalid_argument(
            "guest symbol tail alias is not contiguous: " + key + " and " +
            aliasKey);
    }
    if (!found->second.tailAlias.empty()) {
        if (found->second.tailAlias == aliasKey &&
            found->second.tailAliasCount == tailAliasCount) {
            return;
        }
        throw std::invalid_argument("guest symbol tail alias was registered "
                                    "inconsistently: " + key);
    }
    found->second.tailAlias = aliasKey;
    found->second.tailAliasCount = tailAliasCount;
}

void PmBasicGuestMemory::clearLoadLocalSymbols() noexcept {
    for (auto it = symbols_.begin(); it != symbols_.end();) {
        if (it->second.lifetime == PmGuestLifetime::LoadLocal) {
            it = symbols_.erase(it);
        } else {
            ++it;
        }
    }
}

PmGuestAddress PmBasicGuestMemory::resolveWord(std::string_view name,
                                              std::uint16_t index) const {
    std::string key = normalize(name);
    const auto open = key.rfind('[');
    if (open != std::string::npos) {
        if (key.back() != ']' || open == 0 || open + 2U > key.size()) {
            throw std::invalid_argument("malformed guest array reference: " + key);
        }
        const auto digits = std::string_view(key).substr(open + 1U,
                                                         key.size() - open - 2U);
        std::uint32_t parsed{};
        const auto conversion = std::from_chars(digits.data(),
                                                digits.data() + digits.size(),
                                                parsed, 10);
        if (digits.empty() || conversion.ec != std::errc{} ||
            conversion.ptr != digits.data() + digits.size() ||
            parsed > std::numeric_limits<std::uint16_t>::max()) {
            throw std::invalid_argument("invalid guest array index: " + key);
        }
        if (parsed + index > std::numeric_limits<std::uint16_t>::max()) {
            throw std::out_of_range("guest array index overflows WORD");
        }
        index = static_cast<std::uint16_t>(parsed + index);
        key.resize(open);
    }

    const auto found = symbols_.find(key);
    if (found == symbols_.end()) {
        throw std::out_of_range("unregistered guest symbol: " + key);
    }
    // BBASYS.ASM BBSTRDIM_GET (422) doubles the WORD subscript;
    // BBCOMPIL.ASM BBCLRUN (775-778) adds it to the base offset.
    // JOB014.TXT writes FILM0[2] and [3] despite declaring FILM0[2].
    // Preserve PC-98 address arithmetic within contiguous USER_AREA,
    // but never allow local indices into unrelated virtual regions.
    if (found->second.lifetime == PmGuestLifetime::LoadLocal &&
        found->second.address >= kPc98UserAreaAddress &&
        found->second.address <= kPc98UserAreaAddress + kPc98UserAreaCapacity) {
        const auto address = static_cast<PmGuestAddress>(
            found->second.address + static_cast<std::uint32_t>(index) * 2U);
        if (address >= kPc98UserAreaAddress &&
            static_cast<std::uint32_t>(address) + 2U <=
                kPc98UserAreaAddress + kPc98UserAreaCapacity)
            return address;
        throw std::out_of_range("guest local index exceeds USER_AREA: " + key);
    }
    // PARAMETR.ASM: three consecutive pointer WORDs in each group:
    // DRESS 01B0..01B4, EQUIP 01BA..01BE, ARMS 01C4..01C8.
    // Require the verified virtual adjacency too.
    if (index > 0U && index <= 2U && found->second.count == 1U &&
        found->second.lifetime == PmGuestLifetime::Global) {
        static constexpr std::array<std::array<std::string_view, 3>, 3> groups{{
            {{"DRESS_NAME", "DRESS_PROG", "DRESS_HELP"}},
            {{"EQUIP_NAME", "EQUIP_PROG", "EQUIP_HELP"}},
            {{"ARMS_NAME", "ARMS_PROG", "ARMS_HELP"}}
        }};
        for (const auto& group : groups) {
            for (std::size_t i = 0; i + index < group.size(); ++i) {
                if (key != group[i]) continue;
                const auto adjacent = symbols_.find(std::string(group[i + index]));
                if (adjacent != symbols_.end() && adjacent->second.count == 1U &&
                    adjacent->second.lifetime == found->second.lifetime &&
                    static_cast<std::uint32_t>(found->second.address) + index * 2U == adjacent->second.address)
                    return adjacent->second.address;
            }
        }
    }
    // BBCOMPIL BBCLRUN_TAG_MEMEQU_DIM doubles the subscript and adds
    // it to BX as a WORD. NP2 memr_read16 applies LOW16 before DS
    // translation. RUNNING.TXT can supply FFFFh, normalized by the
    // runtime to 7FFFh. Both schedule arrays have a verified preceding
    // WORD in this virtual DATA layout, as in PARAMETR.ASM.
    if (index == 0x7fffU && (key == "SCHED_SECTION" || key == "SCHED_WORKS")) {
        return static_cast<PmGuestAddress>(found->second.address + index * 2U);
    }

    const auto accessibleCount =
        static_cast<std::uint32_t>(found->second.count) +
        found->second.tailAliasCount;
    // The zero-WORD declaration still has an address record. Expose its
    // base WORD only when inside the virtual USER_AREA, not beyond it.
    const bool zeroLocalBase = found->second.count == 0 &&
        found->second.lifetime == PmGuestLifetime::LoadLocal && index == 0 &&
        static_cast<std::uint32_t>(found->second.address) + 2U <=
            kPc98UserAreaAddress + kPc98UserAreaCapacity;
    if (index >= accessibleCount && !zeroLocalBase) {
        throw std::out_of_range("guest array index exceeds symbol: " + key);
    }

    const auto address = static_cast<std::uint32_t>(found->second.address) +
                         static_cast<std::uint32_t>(index) * 2U;
    return static_cast<PmGuestAddress>(address);
}

bool PmBasicGuestMemory::containsSymbol(std::string_view name) const {
    auto key = normalize(name);
    const auto open = key.rfind('[');
    if (open != std::string::npos) key.resize(open);
    return symbols_.contains(key);
}

void PmBasicGuestMemory::registerCStringBuffer(PmGuestAddress address,
                                              std::uint16_t capacity) {
    if (capacity == 0) {
        throw std::invalid_argument("guest C string buffer has zero capacity");
    }
    requireSpan(address, capacity, "guest C string buffer");
    const auto begin = static_cast<std::uint32_t>(address);
    const auto end = begin + capacity;
    for (const auto& [otherAddress, otherCapacity] : cStringBuffers_) {
        const auto otherBegin = static_cast<std::uint32_t>(otherAddress);
        const auto otherEnd = otherBegin + otherCapacity;
        if (begin == otherBegin && end == otherEnd) return;
        if (begin < otherEnd && otherBegin < end) {
            throw std::invalid_argument("guest C string buffers overlap");
        }
    }
    cStringBuffers_.emplace(address, capacity);
}

void PmBasicGuestMemory::registerCStringPointers(std::string_view name) {
    const auto key = normalize(name);
    if (key.find('[') != std::string::npos) {
        throw std::invalid_argument(
            "guest C string pointer registration requires a base symbol");
    }
    const auto found = symbols_.find(key);
    if (found == symbols_.end()) {
        throw std::out_of_range("unregistered guest C string pointer: " + key);
    }
    found->second.cStringPointer = true;
}

bool PmBasicGuestMemory::containsCStringPointer(
    std::string_view name) const {
    try {
        (void)resolveWord(name);
        auto key = normalize(name);
        const auto open = key.rfind('[');
        if (open != std::string::npos) key.resize(open);
        const auto found = symbols_.find(key);
        return found != symbols_.end() && found->second.cStringPointer;
    } catch (const std::exception&) {
        return false;
    }
}

std::string PmBasicGuestMemory::readCStringPointer(
    std::string_view name) const {
    if (!containsCStringPointer(name)) {
        throw std::out_of_range("not a registered guest C string pointer");
    }
    const auto pointerCell = resolveWord(name);
    const auto target = read16(pointerCell);
    auto buffer = cStringBuffers_.upper_bound(target);
    if (buffer == cStringBuffers_.begin()) {
        throw std::out_of_range("guest C string pointer target is unregistered");
    }
    --buffer;
    const auto offset = static_cast<std::uint32_t>(target) - buffer->first;
    if (offset >= buffer->second) {
        throw std::out_of_range("guest C string pointer target is unregistered");
    }
    return readCString(target, static_cast<std::size_t>(buffer->second) - offset);
}

void PmBasicGuestMemory::writeCStringPointer(std::string_view name,
                                            std::string_view value) {
    if (!containsCStringPointer(name)) {
        throw std::out_of_range("not a registered guest C string pointer");
    }
    const auto pointerCell = resolveWord(name);
    const auto target = read16(pointerCell);
    auto buffer = cStringBuffers_.upper_bound(target);
    if (buffer == cStringBuffers_.begin()) {
        throw std::out_of_range("guest C string pointer target is unregistered");
    }
    --buffer;
    const auto offset = static_cast<std::uint32_t>(target) - buffer->first;
    if (offset >= buffer->second) {
        throw std::out_of_range("guest C string pointer target is unregistered");
    }
    writeCStringBuffer(target, value);
}

std::string PmBasicGuestMemory::readCString(PmGuestAddress address) const {
    std::string result;
    for (std::size_t offset = 0; offset < kByteSize - address; ++offset) {
        const auto value = bytes_[static_cast<std::size_t>(address) + offset];
        if (value == 0) return result;
        result.push_back(static_cast<char>(value));
    }
    throw std::out_of_range("guest C string is not terminated in DATA image");
}

std::string PmBasicGuestMemory::readCString(PmGuestAddress address,
                                           std::size_t maximumBytes) const {
    requireSpan(address, maximumBytes, "guest C string read");
    std::string result;
    result.reserve(maximumBytes);
    for (std::size_t offset = 0; offset < maximumBytes; ++offset) {
        const auto value = bytes_[static_cast<std::size_t>(address) + offset];
        if (value == 0) break;
        result.push_back(static_cast<char>(value));
    }
    return result;
}

std::optional<PmGuestAddress> PmBasicGuestMemory::cStringBufferStart(
    PmGuestAddress address) const noexcept {
    auto buffer = cStringBuffers_.upper_bound(address);
    if (buffer == cStringBuffers_.begin()) return std::nullopt;
    --buffer;
    if (static_cast<std::uint32_t>(address) - buffer->first >= buffer->second)
        return std::nullopt;
    return buffer->first;
}

bool PmBasicGuestMemory::containsCStringBuffer(
    PmGuestAddress address) const noexcept {
    return cStringBufferStart(address).has_value();
}

std::string PmBasicGuestMemory::readCStringBuffer(
    PmGuestAddress address) const {
    auto buffer = cStringBuffers_.upper_bound(address);
    if (buffer == cStringBuffers_.begin()) {
        throw std::out_of_range("guest C string buffer address is unregistered");
    }
    --buffer;
    const auto offset = static_cast<std::uint32_t>(address) - buffer->first;
    if (offset >= buffer->second) {
        throw std::out_of_range("guest C string buffer address is unregistered");
    }
    return readCString(address, static_cast<std::size_t>(buffer->second) - offset);
}

void PmBasicGuestMemory::writeCStringBuffer(PmGuestAddress address,
                                           std::string_view value) {
    auto buffer = cStringBuffers_.upper_bound(address);
    if (buffer == cStringBuffers_.begin()) {
        throw std::out_of_range("guest C string buffer address is unregistered");
    }
    --buffer;
    const auto offset = static_cast<std::uint32_t>(address) - buffer->first;
    if (offset >= buffer->second) {
        throw std::out_of_range("guest C string buffer address is unregistered");
    }
    const auto capacity = static_cast<std::size_t>(buffer->second) - offset;
    writeCString(address, capacity, value);
}

void PmBasicGuestMemory::writeCString(PmGuestAddress address,
                                      std::string_view value) {
    requireSpan(address, value.size() + 1U, "guest C string write");
    auto offset = static_cast<std::size_t>(address);
    for (const auto character : value) {
        bytes_[offset++] = static_cast<std::uint8_t>(
            static_cast<unsigned char>(character));
    }
    bytes_[offset] = 0;
}

void PmBasicGuestMemory::writeCString(PmGuestAddress address,
                                     std::size_t capacity,
                                     std::string_view value) {
    requireSpan(address, capacity, "guest fixed C string write");
    if (value.size() > capacity) {
        throw std::length_error("guest C string exceeds its fixed buffer: " +
                                std::to_string(value.size()) + " > " +
                                std::to_string(capacity));
    }
    const auto begin = bytes_.begin() + static_cast<std::ptrdiff_t>(address);
    std::fill_n(begin, static_cast<std::ptrdiff_t>(capacity), std::uint8_t{0});
    std::transform(value.begin(), value.end(), begin, [](char character) {
        return static_cast<std::uint8_t>(static_cast<unsigned char>(character));
    });
}

void registerPc98DefaultTextTables(PmBasicGuestMemory& memory) {
    // DEFTBL.ASM:23-84: resident WORD pointers to NUL-terminated CP932 DATA.
    // Virtual DATA 3a00..3fff is disjoint from parameter words, USERAREA,
    // source stack and dynamic buffers. Not original linked DOS addresses.
    // Repeated registration preserves the resident table contents.
    std::uint16_t word = 0x3a00, text = 0x3b00;
    const auto table = [&](const char* name, std::initializer_list<std::string_view> values) {
        const bool absent = !memory.containsSymbol(name);
        if (absent) {
            memory.registerWords(name, word, static_cast<std::uint16_t>(values.size()), PmGuestLifetime::Global);
            memory.registerCStringPointers(name);
        }
        std::uint16_t i = 0;
        for (const auto value : values) {
            const auto capacity = static_cast<std::uint16_t>(value.size() + 1);
            if (absent) {
                memory.registerCStringBuffer(text, capacity);
                memory.writeCString(text, capacity, value);
                memory.write16(memory.resolveWord(name, i), text);
            }
            text += capacity;
            ++i;
        }
        word += static_cast<std::uint16_t>(values.size() * 2);
    };
    table("DEF_STR_BROOD", {
        "\x82\x60", // SBRD0
        "\x82\x61", // SBRD1
        "\x82\x6e", // SBRD2
        "\x82\x60\x82\x61", // SBRD3
    });
    table("DEF_STR_SIKYU", {
        "\x94\x92\x97\x72\x8b\x7b", // SKYU0
        "\x8b\xe0\x8b\x8d\x8b\x7b", // SKYU1
        "\x91\x6f\x8e\x99\x8b\x7b", // SKYU2
        "\x8b\x90\x8a\x49\x8b\x7b", // SKYU3
        "\x8e\x82\x8e\x71\x8b\x7b", // SKYU4
        "\x8f\x88\x8f\x97\x8b\x7b", // SKYU5
        "\x93\x56\x94\x89\x8b\x7b", // SKYU6
        "\x93\x56\xe5\xb6\x8b\x7b", // SKYU7
        "\x90\x6c\x94\x6e\x8b\x7b", // SKYU8
        "\x96\x81\xe3\xb9\x8b\x7b", // SKYU9
        "\x95\xf3\x95\x72\x8b\x7b", // SKYU10
        "\x91\x6f\x8b\x9b\x8b\x7b", // SKYU11
    });
    table("DEF_STR_STAR", {
        "\x91\xbe\x97\x7a\x90\x5f\x83\x5c\x83\x8b", // STAR0
        "\x8c\x8e\x90\x5f\x83\x55\x81\x45\x83\x80\x81\x5b\x83\x93", // STAR1
        "\x89\xce\x90\xaf\x90\x5f\x83\x7d\x81\x5b\x83\x59", // STAR2
        "\x90\x85\x90\xaf\x90\x5f\x83\x7d\x81\x5b\x83\x4c\x83\x85\x83\x8a\x81\x5b", // STAR3
        "\x96\xd8\x90\xaf\x90\x5f\x83\x57\x83\x85\x83\x73\x83\x5e\x81\x5b", // STAR4
        "\x8b\xe0\x90\xaf\x90\x5f\x83\x72\x81\x5b\x83\x69\x83\x58", // STAR5
        "\x93\x79\x90\xaf\x90\x5f\x83\x54\x83\x5e\x81\x5b\x83\x93", // STAR6
        "\x93\x56\x89\xa4\x90\xaf\x90\x5f\x83\x45\x83\x89\x83\x6b\x83\x58", // STAR7
        "\x8a\x43\x89\xa4\x90\xaf\x90\x5f\x83\x6c\x83\x76\x83\x60\x83\x85\x81\x5b\x83\x93", // STAR8
        "\x96\xbb\x89\xa4\x90\xaf\x90\x5f\x83\x6e\x81\x5b\x83\x66\x83\x58", // STAR9
    });
    table("DEF_STR_LEVEL", {
        "\x8f\x89\x8b\x89", // LVL0
        "\x92\x86\x8b\x89", // LVL1
        "\x8f\xe3\x8b\x89", // LVL2
        "\xcf\xbd\xc0\xb0", // LVL3
    });
    table("DEF_MSG_CANCEL", {
        "\x82\xe2\x82\xdf\x82\xe9", // MSG_CANCEL
    });
    table("DEF_MSG_EXPAND", {
        "\x91\x4f\x82\xc9\x96\xdf\x82\xe9", // MSG_EXP00
        "\x82\xd9\x82\xa9\x82\xcc\x95\xa8", // MSG_EXP01
    });
    table("DEF_MSG_EXPFNC", {
        "\x95\x90\x8a\xed\x8a\x4f\x82\xb7", // MSG_EXF00
        "\x96\x68\x8b\xef\x8a\x4f\x82\xb7", // MSG_EXF01
    });
}

void registerPc98SharedStrValBuffer(PmBasicGuestMemory& memory) {
    // Idempotent for checkpoint restoration: never erase resident bytes.
    const bool alreadyRegistered =
        memory.cStringBufferStart(kPc98SharedStrValBufferAddress) ==
        kPc98SharedStrValBufferAddress;
    memory.registerCStringBuffer(kPc98SharedStrValBufferAddress,
                                 kPc98SharedStrValBufferCapacity);
    if (!alreadyRegistered)
        memory.writeCStringBuffer(kPc98SharedStrValBufferAddress,
                                  std::string(24, ' '));
}

void registerPc98UserString(PmBasicGuestMemory& memory) {
    const bool exists = memory.containsSymbol("USERSTRING");
    memory.registerWords("USERSTRING", kPc98UserStringPointerWord, 1, PmGuestLifetime::Global);
    if (!exists) memory.write16(kPc98UserStringPointerWord, kPc98UserStringAddress);
    // Old checkpoints registered a larger buffer; retain that registration
    // for existing pointers, but the compiler never writes beyond 258 bytes.
    if (memory.cStringBufferStart(kPc98UserStringAddress) != kPc98UserStringAddress)
        memory.registerCStringBuffer(kPc98UserStringAddress, kPc98UserStringCapacity);
}

void registerPc98StringStackWords(PmBasicGuestMemory& memory) {
    const auto cell = [&memory](const char* name, PmGuestAddress address, std::uint16_t initial) {
        const bool exists = memory.containsSymbol(name);
        memory.registerWords(name, address, 1, PmGuestLifetime::Global);
        if (!exists) memory.write16(address, initial);
    };
    cell("STRINGSTACKPNT", kPc98StringStackCursorWord, 0);
    memory.registerWords("PM2_STRINGSTACKPNT", kPc98StringStackCursorWord, 1, PmGuestLifetime::Global);
    cell("STRINGSTACKMAX", kPc98StringStackMaximumWord, kPc98SourceStringStackCapacity);
    cell("STRINGSTACKBUF", kPc98StringStackBaseWord, kPc98SourceStringStackAddress);
    cell("NULSTRING", kPc98NullStringPointerWord, kPc98NullStringAddress);
    cell("FLAGERROR", kPc98FlagErrorWord, 0);
}

void registerPc98DefinitionWords(PmBasicGuestMemory& memory) {
    const auto cell = [&memory](const char* name, PmGuestAddress address, std::uint16_t initial) {
        const bool exists = memory.containsSymbol(name);
        memory.registerWords(name, address, 1, PmGuestLifetime::Global);
        if (!exists) memory.write16(address, initial);
    };
    cell("USER_FREE_AREA", kPc98UserFreeAreaWord, kPc98UserAreaAddress);
    cell("USER_FREE_OFST", kPc98UserFreeOffsetWord, kPc98UserAreaAddress);
    cell("USER_FREE_WORD", kPc98UserFreeWordsWord, kPc98UserAreaCapacity / 2);
    cell("USER_FREE_FWORD", kPc98UserRemainingWordsWord, kPc98UserAreaCapacity / 2);
    cell("TCHR_SYM_SIZ", kPc98TchrSymbolSizeWord, kPc98TchrSymbolCapacity);
    cell("TCHR_SYM_FSIZ", kPc98TchrSymbolRemainingWord, kPc98TchrSymbolCapacity);
    cell("TCHR_SYM_OFST", kPc98TchrSymbolOffsetWord, 0);
    cell("TCHR_SYM_FOFST", kPc98TchrSymbolFreeOffsetWord, 0);
    cell("TCHR_ADR_MAX", kPc98TchrAddressMaxWord, kPc98TchrAddressCapacity);
    cell("TCHR_ADR_FMAX", kPc98TchrAddressRemainingWord, kPc98TchrAddressCapacity);
    cell("TCHR_ADR_OFST", kPc98TchrAddressOffsetWord, 0);
    cell("TCHR_ADR_FOFST", kPc98TchrAddressFreeOffsetWord, 0);
}

void registerPc98CounterAliases(PmBasicGuestMemory& memory) {
    for (int i = 1; i <= 8; ++i) {
        const auto suffix = std::to_string(i);
        const auto alias = "C" + suffix;
        const auto word = memory.resolveWord("USR_CNT" + suffix);
        if (!memory.containsSymbol(alias))
            memory.registerWords(alias, word, 1, PmGuestLifetime::Global);
    }
}

void registerPc98ScannerWords(PmBasicGuestMemory& memory) {
    const auto cell = [&memory](const char* name, PmGuestAddress address, std::uint16_t initial) {
        const bool exists = memory.containsSymbol(name);
        memory.registerWords(name, address, 1, PmGuestLifetime::Global);
        if (!exists) memory.write16(address, initial);
    };
    cell("SYMOFST", kPc98SymbolOffsetWord, 0);
    cell("SYMSEGM", kPc98SymbolSegmentWord, 0);
    cell("SOUSYMOFST", kPc98SourceSymbolOffsetWord, 0);
    cell("SOUSYMSEGM", kPc98SourceSymbolSegmentWord, 0);
    cell("DIM_OFST", kPc98DimensionOffsetWord, 0);
    cell("STRSYMLEN", kPc98StrSymbolLengthWord, 0);
    cell("STRSYMMAX", kPc98StrSymbolMaximumWord, 32);
    cell("STRSYMBOL", kPc98StrSymbolPointerWord, kPc98StrSymbolAddress);
    cell("DEFSYMLEN", kPc98DefSymbolLengthWord, 0);
    cell("DEFSYMMAX", kPc98DefSymbolMaximumWord, 32);
    cell("DEFSYMBOL", kPc98DefSymbolPointerWord, kPc98DefSymbolAddress);
    memory.registerCStringBuffer(kPc98StrSymbolAddress, kPc98SymbolScratchCapacity);
    memory.registerCStringBuffer(kPc98DefSymbolAddress, kPc98SymbolScratchCapacity);
    memory.registerCStringBuffer(kPc98CommandWordAddress, kPc98CommandWordCapacity);
}

void registerPc98JumpWords(PmBasicGuestMemory& memory) {
    const auto cell = [&memory](const char* name, PmGuestAddress address, std::uint16_t initial) {
        const bool exists = memory.containsSymbol(name);
        memory.registerWords(name, address, 1, PmGuestLifetime::Global);
        if (!exists) memory.write16(address, initial);
    };
    cell("JMPTBLSIZE", kPc98JumpLabelSizeWord, kPc98JumpLabelCapacity);
    cell("JMPTBLDLEN", kPc98JumpLabelLengthWord, 0);
    cell("JMPTBLOFS", kPc98JumpLabelOffsetWord, 2 * kPc98JumpAddressCapacity);
    cell("JMPADTBLDIM", kPc98JumpAddressMaximumWord, kPc98JumpAddressCapacity);
    cell("JMPADTBLCNT", kPc98JumpAddressCountWord, 0);
    cell("JMPADTBLOFS", kPc98JumpAddressOffsetWord, 0);
    cell("LABEL_PNT", kPc98LabelPointerWord, 0);
    cell("TEXTPSTARTOFS", kPc98TextStartWord, 4);
    cell("TEXTPLEN", kPc98TextLengthWord, 0);
    const bool hadStack = memory.containsSymbol("TEXTSTACK");
    memory.registerWords("TEXTSTACK", kPc98TextStackAddress,
                         kPc98TextStackStorageWords, PmGuestLifetime::Global);
    if (!hadStack) for (unsigned i = 0; i < kPc98TextStackStorageWords; ++i)
        memory.write16(kPc98TextStackAddress + 2U*i, 0);
    cell("TEXTSTACK_MXP", kPc98TextStackMaximumWord, 32);
    cell("TEXTSTACKPNT", kPc98TextStackCursorWord, 0);
}

void registerPc98CompileWords(PmBasicGuestMemory& memory) {
    const auto cell = [&memory](const char* name, PmGuestAddress address, std::uint16_t initial) {
        const bool exists = memory.containsSymbol(name);
        memory.registerWords(name, address, 1, PmGuestLifetime::Global);
        if (!exists) memory.write16(address, initial);
    };
    const bool hadBuffers = memory.containsSymbol("COMPLINESIZE");
    cell("COMPLINESIZE", kPc98CompileSizeWord, kPc98CompileCapacity);
    cell("COMPLINESOU", kPc98CompileSourceWord, kPc98CompileSourceAddress);
    cell("COMPLINEBIN", kPc98CompileBinaryWord, kPc98CompileBinaryAddress);
    cell("PNTSOU", kPc98CompileSourceCursorWord, 0);
    cell("PNTBIN", kPc98CompileBinaryCursorWord, 0);
    cell("NOWTEXTPOINT", kPc98CompileNowTextWord, 0);
    cell("CLINELEN", kPc98CompileLineLengthWord, 0);
    cell("CBINALEN", kPc98CompileBinaryLengthWord, 0);
    memory.registerCStringBuffer(kPc98CompileSourceAddress, kPc98CompileStorage);
    if (!hadBuffers) for (unsigned i=0;i<2U*kPc98CompileStorage;++i)
        memory.write8(kPc98CompileSourceAddress+i,0);
}

void resetPc98DefinitionWords(PmBasicGuestMemory& memory) {
    // BBDEFCLEAR copies the initial DATA words, not the initial constants.
    memory.write16(kPc98TchrSymbolRemainingWord, memory.read16(kPc98TchrSymbolSizeWord));
    memory.write16(kPc98TchrAddressRemainingWord, memory.read16(kPc98TchrAddressMaxWord));
    memory.write16(kPc98TchrSymbolFreeOffsetWord, memory.read16(kPc98TchrSymbolOffsetWord));
    memory.write16(kPc98TchrAddressFreeOffsetWord, memory.read16(kPc98TchrAddressOffsetWord));
    memory.write16(kPc98UserFreeOffsetWord, memory.read16(kPc98UserFreeAreaWord));
    memory.write16(kPc98UserRemainingWordsWord, memory.read16(kPc98UserFreeWordsWord));
}

void registerPc98CoreSourceGlobals(PmBasicGuestMemory& memory) {
    registerPc98DefaultTextTables(memory);
    registerPc98StringStackWords(memory);
    registerPc98DefinitionWords(memory);
    registerPc98ScannerWords(memory);
    registerPc98JumpWords(memory);
    registerPc98CompileWords(memory);
    registerPc98UserString(memory);
    constexpr auto global = PmGuestLifetime::Global;
    memory.registerCStringBuffer(kPc98SourceStringStackAddress,
                                 kPc98SourceStringStackStorage);
    memory.registerCStringBuffer(kPc98NullStringAddress, 2);
    memory.registerCStringBuffer(kPc98DummyStringAddress, 2);
    memory.registerCStringBuffer(kPc98SharedStrBufferAddress,
                                 kPc98SharedStrBufferCapacity);
    // Source DATA initializer: 255 spaces followed by two zero bytes.
    memory.writeCString(kPc98SharedStrBufferAddress, std::string(255, ' '));
    registerPc98SharedStrValBuffer(memory);
    memory.registerCStringBuffer(kPc98DecimalBufferAddress, kPc98DecimalBufferCapacity);
    memory.registerCStringBuffer(kPc98UserAreaAddress,
                                 kPc98UserAreaCapacity);
    memory.writeCString(kPc98NullStringAddress, "");
    memory.writeCString(kPc98DummyStringAddress, "");
    memory.registerWords("CRTSKP", kPc98PaletteSkipWordAddress, 16,
                         PmGuestLifetime::Global);
    // Source PLTEFC.ASM, DATA: the seven WORDs at the linked retail offsets
    // 6450h..645Ch. The virtual addresses below never claim to be the
    // actual 8086 addresses; the test oracle binds the explicit alias.
    constexpr std::array<std::string_view, 7> paletteEffectNames{
        "OLCOLS", "OLCOLE", "STCOL", "STPDEV", "STPTIM", "STPOFF", "PROPRT"};
    for (std::size_t i = 0; i < paletteEffectNames.size(); ++i)
        memory.registerWords(std::string(paletteEffectNames[i]),
            static_cast<PmGuestAddress>(kPc98PaletteEffectWordAddress + 2U*i),
            1, global);
    // ASM initialized STPDEV=20 and STPOFF=1. A zeroed guest image would
    // otherwise spuriously stop an effect during the first PLTMIX call.
    memory.write16(memory.resolveWord("STPDEV"), 20U);
    memory.write16(memory.resolveWord("STPOFF"), 1U);
    memory.registerWords("TEXTPSEG", kPc98TextPointersWordAddress, 1, global);
    memory.registerWords("TEXTPOFS", kPc98TextPointersWordAddress+2U, 1, global);
    // KS2TBL.ASM declares TEXTPSEG DW TEXTBUF and TEXTPOFS DW TEXT_TOP.
    // TEXTBUF is an absolute EQU, not an address relocated by the MZ loader.
    memory.write16(kPc98TextPointersWordAddress, 0x8ff0U);
    memory.write16(kPc98TextPointersWordAddress + 2U, 4U);
    const auto addSeries = [&memory](std::uint32_t& address,
                                     std::initializer_list<std::string_view> names) {
        for (const auto name : names) {
            memory.registerWords(std::string(name),
                                 static_cast<PmGuestAddress>(address), 1,
                                 PmGuestLifetime::Global);
            address += 2U;
        }
    };
    const auto addArray = [&memory](std::uint32_t& address,
                                    std::string_view name,
                                    std::uint16_t count) {
        memory.registerWords(std::string(name),
                             static_cast<PmGuestAddress>(address), count,
                             PmGuestLifetime::Global);
        address += static_cast<std::uint32_t>(count) * 2U;
    };

    // KS2TBL.ASM REG_TABLE is a contiguous sequence of 18 WORDs. Register the
    // individual cells so public register names and the table order share
    // their original two-byte adjacency without overlapping symbol spans.
    std::uint32_t address = kPc98VirtualRegisterTableAddress;
    constexpr std::array<std::string_view, 8> registers{
        "REG_AX", "REG_BX", "REG_CX", "REG_DX",
        "REG_SI", "REG_DI", "REG_BP", "REG_ES",
    };
    constexpr std::array<std::string_view, 8> registerAliases{
        "AX", "BX", "CX", "DX", "SI", "DI", "BP", "ES",
    };
    for (std::size_t i = 0; i < registers.size(); ++i) {
        const auto cell = static_cast<PmGuestAddress>(address);
        memory.registerWords(std::string(registers[i]), cell, 1, global);
        memory.registerWords(std::string(registerAliases[i]), cell, 1, global);
        address += 2U;
    }
    addSeries(address, {"USR_CNT1", "USR_CNT2", "USR_CNT3", "USR_CNT4",
                        "USR_CNT5", "USR_CNT6", "USR_CNT7", "USR_CNT8",
                        "ISLCT", "ISITM"});
    registerPc98CounterAliases(memory);

    // PARAMETR.ASM contiguous parameter blocks. The chosen virtual offsets
    // preserve every listed block's source order and array stride; they are
    // not claims about the unavailable linked DATA segment base.
    address = 0x1000;
    addSeries(address, {"B_TAIRYOKU", "B_KINRYOKU", "B_CHINOH", "B_KIHIN",
                        "B_IROKE", "B_MORALS", "B_SHINKOH", "B_INGYO",
                        "B_KANJUSEI", "B_STRESS"});

    address = 0x1020;
    addSeries(address, {"H_SENSHI", "H_MAHO", "H_SYAKOH", "H_KAJI",
                        "V_SENTOH", "V_KOUGEKI", "V_BOUGYO", "V_MAHOGIJUTSU",
                        "V_MARYOKU", "V_KOHMARYOKU", "V_REIGI", "V_GEIJYUTSU",
                        "V_WAJYUTU", "V_RYOURI", "V_SOUJISENTAKU", "V_KIDATE",
                        "V_KOGK_KIN", "T_SENTOH", "T_KOUGEKI", "T_BOUGYO",
                        "T_MAHOGIJUTSU", "T_MARYOKU", "T_KOHMARYOKU", "T_REIGI",
                        "T_GEIJYUTSU", "T_WAJYUTU", "T_RYOURI", "T_SOUJISENTAKU",
                        "T_KIDATE", "T_BK_SENTOH", "T_BK_KOUGEKI", "T_BK_BOUGYO",
                        "T_BK_MAHOGIJUTSU", "T_BK_MARYOKU", "T_BK_KOHMARYOKU",
                        "T_BK_REIGI", "T_BK_GEIJYUTSU", "T_BK_WAJYUTU", "T_BK_RYOURI",
                        "T_BK_SOUJISENTAKU", "T_BK_KIDATE", "H_BK_SENSHI",
                        "H_BK_MAHO", "H_BK_SYAKOH", "H_BK_KAJI"});

    address = 0x1200;
    addSeries(address, {"NAME_FIRST_LEN", "NAME_FAMILY_LEN"});
    memory.registerWords("NAME_FIRST", static_cast<PmGuestAddress>(address), 2, global);
    address += 4U;
    memory.registerWords("NAME_FAMILY", static_cast<PmGuestAddress>(address), 2, global);

    address = 0x1210;
    for (const auto name : {"P_BLOOD", "P_NENREI", "P_BORTHDAY", "P_BORTHMONTH",
                            "P_BORTHYEAR", "P_SHIKYU", "P_SYUGOSEI"}) {
        memory.registerWords(name, static_cast<PmGuestAddress>(address), 2, global);
        address += 4U;
    }
    addSeries(address, {"P_SHINCHO", "P_TAIJYU", "P_BUST", "P_WAIST", "P_HIP"});

    address = 0x1280;
    addSeries(address, {"W_HP_MAX", "W_MP_MAX", "W_HP", "W_MP", "W_SENI"});

    address = 0x12a0;
    addSeries(address, {"S_BYOUKI", "S_HIKOUKA"});
    memory.registerWords("S_JINMYAKU", static_cast<PmGuestAddress>(address), 12, global);
    address += 24U;
    addSeries(address, {"FLAG_BYOUKI", "FLAG_HIKOUKA", "FLAG_RENAI", "FLAG_KENKO",
                        "GIRL_BODY", "GIRL_FACE", "GIRL_BREAST", "GIRL_DAMEG"});

    address = 0x2000;
    addSeries(address, {"ITEM_NAME_LEN", "ITEM_PROG_LEN", "ITEM_HELP_LEN",
                        "ROOM_PIC", "DRESS_NUM", "DRESS_ICON", "DRESS_GOLD",
                        "DRESS_NAME", "DRESS_PROG", "DRESS_HELP", "EQUIP_ICON",
                        "EQUIP_GOLD", "EQUIP_NAME", "EQUIP_PROG", "EQUIP_HELP",
                        "ARMS_ICON", "ARMS_GOLD", "ARMS_NAME", "ARMS_PROG",
                        "ARMS_HELP", "ITEM_MAX", "ITEM_DIM"});
    for (const auto name : {"ITEM_ICON", "ITEM_GOLD", "ITEM_ATTR", "ITEM_NAME",
                            "ITEM_PROG", "ITEM_HELP"}) {
        memory.registerWords(name, static_cast<PmGuestAddress>(address), 50, global);
        address += 100U;
    }

    // Source DATA initializers that are observable before the first save load.
    memory.write16(memory.resolveWord("NAME_FIRST_LEN"), 32);
    memory.write16(memory.resolveWord("NAME_FAMILY_LEN"), 32);
    memory.write16(memory.resolveWord("NAME_FIRST"), 0x8000);
    memory.write16(memory.resolveWord("NAME_FIRST", 1), 0x8060);
    memory.write16(memory.resolveWord("NAME_FAMILY"), 0x8020);
    memory.write16(memory.resolveWord("NAME_FAMILY", 1), 0x8080);
    memory.write16(memory.resolveWord("ITEM_NAME_LEN"), 16);
    memory.write16(memory.resolveWord("ITEM_PROG_LEN"), 64);
    memory.write16(memory.resolveWord("ITEM_HELP_LEN"), 18);
    memory.write16(memory.resolveWord("ROOM_PIC"), 5);
    memory.write16(memory.resolveWord("DRESS_NAME"), 0xa000);
    memory.write16(memory.resolveWord("DRESS_PROG"), 0xa020);
    memory.write16(memory.resolveWord("DRESS_HELP"), 0xa080);
    memory.write16(memory.resolveWord("EQUIP_NAME"), 0xa100);
    memory.write16(memory.resolveWord("EQUIP_PROG"), 0xa120);
    memory.write16(memory.resolveWord("EQUIP_HELP"), 0xa180);
    memory.write16(memory.resolveWord("ARMS_NAME"), 0xa200);
    memory.write16(memory.resolveWord("ARMS_PROG"), 0xa220);
    memory.write16(memory.resolveWord("ARMS_HELP"), 0xa280);
    memory.write16(memory.resolveWord("ITEM_DIM"), 50);
    memory.write16(memory.resolveWord("GIRL_BODY"), 1);
    memory.write16(memory.resolveWord("GIRL_FACE"), 1);
    for (std::uint16_t index = 0; index < 50; ++index) {
        memory.write16(memory.resolveWord("ITEM_NAME", index),
                       static_cast<std::uint16_t>(0x8400U + index * 16U));
        memory.write16(memory.resolveWord("ITEM_PROG", index),
                       static_cast<std::uint16_t>(0x8800U + index * 64U));
        memory.write16(memory.resolveWord("ITEM_HELP", index),
                       static_cast<std::uint16_t>(0x9500U + index * 18U));
    }

    // Source string variables are WORD pointers to bounded byte buffers.
    // Keep buffer boundaries explicit: item arrays are packed without an
    // extra terminator byte between entries in PARAMETR.ASM.
    for (const auto& [buffer, capacity] : {
             std::pair<PmGuestAddress, std::uint16_t>{0x8000, 32},
             {0x8020, 32}, {0x8060, 32}, {0x8080, 32},
             {0xa000, 16}, {0xa020, 64}, {0xa080, 18},
             {0xa100, 16}, {0xa120, 64}, {0xa180, 18},
             {0xa200, 16}, {0xa220, 64}, {0xa280, 18},
             {kPc98HealthCareBufferAddress, kPc98HealthCareBufferCapacity}}) {
        memory.registerCStringBuffer(buffer, capacity);
    }
    for (std::uint16_t index = 0; index < 50; ++index) {
        memory.registerCStringBuffer(
            static_cast<PmGuestAddress>(0x8400U + index * 16U), 16);
        memory.registerCStringBuffer(
            static_cast<PmGuestAddress>(0x8800U + index * 64U), 64);
        memory.registerCStringBuffer(
            static_cast<PmGuestAddress>(0x9500U + index * 18U), 18);
    }
    for (const auto name : {"NAME_FIRST", "NAME_FAMILY", "DRESS_NAME",
                            "DRESS_PROG", "DRESS_HELP", "EQUIP_NAME",
                            "EQUIP_PROG", "EQUIP_HELP", "ARMS_NAME",
                            "ARMS_PROG", "ARMS_HELP", "ITEM_NAME",
                            "ITEM_PROG", "ITEM_HELP"}) {
        memory.registerCStringPointers(name);
    }
    memory.writeCString(0x8000, 32, "\x83\x49\x83\x8a\x81\x5b\x83\x75");
    memory.writeCString(0x8020, 32, "\x83\x49\x83\x43\x83\x8b");
    memory.writeCString(0x8060, 32, "\x83\x8a\x83\x6d\x81\x5b\x83\x8b");
    memory.writeCString(0x8080, 32, "\x83\x49\x83\x43\x83\x8b");
    memory.writeCString(kPc98HealthCareBufferAddress, kPc98HealthCareBufferCapacity,
                        "\x83\x66\x83\x74\x83\x48\x83\x8b\x83\x67");

    // PARAMETR.ASM counter block (PARA_COUNTER_TOP..END).
    address = 0x3000;
    addArray(address, "RUN_OSHIRO", 10);
    addArray(address, "RUN_MACHI", 6);
    addArray(address, "RUN_TALK", 4);
    addArray(address, "RUN_KENKOH", 5);
    addArray(address, "RUN_SYUGOSEI", 4);
    addArray(address, "RUN_KITAERU", 11);
    addArray(address, "RUN_ARBEIT", 32);
    addArray(address, "GRA_ARBEIT", 16);
    addArray(address, "RUN_MUSYA", 5);
    addArray(address, "RUN_BACANCE", 3);
    addArray(address, "RUN_SYUKAKUSAI", 5);
    memory.registerWordsTailAlias("RUN_BACANCE", "RUN_SYUKAKUSAI", 3);
    addArray(address, "RUN_MONTH", 60);

    // Additional parameter blocks retain their source declaration order.
    address = 0x3200;
    addSeries(address, {"URA_BREAST_TYPE", "URA_HIP_TYPE", "URA_PRINCE",
                        "URA_FATHER", "URA_STEWARD", "URA_MOTHER_LOVE",
                        "URA_KILL_MONSTR"});

    address = 0x3300;
    addSeries(address, {"E_RIVAL", "E_KAISIN", "E_KEN", "E_COOL", "E_HOT",
                        "E_COLX", "E_HOTX", "E_SEIREI", "E_UNICOON", "E_DEVIL",
                        "E_BENUS", "E_CAT", "E_MERMAID", "E_PROPOSAL",
                        "E_COOK_WIN", "E_EAT_EGG", "E_MAX_MP", "E_RWAY",
                        "E_EV_SKIP"});
    addArray(address, "E_ETC", 114);
    addArray(address, "FLG_TAKARA", 14);

    address = 0x3500;
    addSeries(address, {"VAL_YEAR", "VAL_MONTH", "VAL_WEEK", "VAL_DAY",
                        "VAL_A_DAY", "VAL_M_END", "TM_SEASON", "FLG_SHOGATSU",
                        "FLG_URUBI", "FLG_CHRISTMAS_EVE", "FLG_G_BORTH",
                        "FLG_M_BORTH", "FLG_HOLIDAY", "FLG_SYUKAKU"});
    memory.write16(memory.resolveWord("VAL_YEAR"), 1990);
    memory.write16(memory.resolveWord("VAL_MONTH"), 11);
    memory.write16(memory.resolveWord("VAL_WEEK"), 2);
    memory.write16(memory.resolveWord("VAL_DAY"), 15);
    memory.write16(memory.resolveWord("VAL_M_END"), 30);
    memory.write16(memory.resolveWord("TM_SEASON"), 1);

    address = 0x3600;
    addSeries(address, {"S_HEALTH_CARE_LEN", "S_HEALTH_CARE"});
    memory.write16(memory.resolveWord("S_HEALTH_CARE_LEN"), kPc98HealthCareBufferCapacity);
    memory.write16(memory.resolveWord("S_HEALTH_CARE"), kPc98HealthCareBufferAddress);
    memory.registerCStringPointers("S_HEALTH_CARE");

    address = kPc98HealthCareBufferAddress + kPc98HealthCareStorage;
    addArray(address, "SCHED_SECTION", 3);
    addArray(address, "SCHED_WORKS", 3);
    addArray(address, "SCH_STARTDAY", 3);
    addArray(address, "SCH_ENDDAY", 3);
    addSeries(address, {"SCH_COUNT", "SCH_NOW", "SCH_SYUKAKUSAI"});
    // PARAMETR.ASM 1210..1216: consecutive WORD arrays. BBCOMPIL
    // doubles the index without checking the array extent. In particular
    // RUNNING's index 3 reads the first WORD of the next declaration.
    // Keep aliases limited to the verified immediately adjacent symbols.
    memory.registerWordsTailAlias("SCHED_SECTION", "SCHED_WORKS", 3);
    memory.registerWordsTailAlias("SCHED_WORKS", "SCH_STARTDAY", 3);
    memory.registerWordsTailAlias("SCH_STARTDAY", "SCH_ENDDAY", 3);
    memory.registerWordsTailAlias("SCH_ENDDAY", "SCH_COUNT", 1);

    address = 0x3800;
    addArray(address, "ENDNM", 20);
    address = 0x3900;
    addArray(address, "IDBG", 10);

    // GOLD_GIRL is a split 32-bit accumulator (low/high WORDs), not a
    // standalone signed source WORD. GOLD_UPPER is a DWORD constant. Keep
    // both out of the narrow WORD registry until the dword bridge is wired.
}

} // namespace pm2
