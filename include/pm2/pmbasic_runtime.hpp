#pragma once

#include "pm2/native_api.hpp"
#include "pm2/pmbasic_guest_memory.hpp"
#include "pm2/pmbasic_ir.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pm2 {

struct NativeCallTrace {
    PmSourceLocation location;
    std::string name;
    PmBasicAbiState abi;
    std::vector<std::string> argumentExpressions;
};

struct PmBasicPendingSourceCall {
    bool active{};
    std::string name;
    PmSourceLocation location;
    bool inlineCommand{};
    std::size_t inlineCommandIndex{};
    std::array<std::int32_t, 8> inputRegisters{};
    std::vector<std::string> stringArguments;
    std::vector<std::string> argumentExpressions;
};

// Persistent execution state for a script scheduler.  The original PM-BASIC
// program crosses native/UI and LOAD boundaries frequently, so a host cannot
// re-enter run() with a fresh instruction pointer without changing behaviour.
// This context intentionally contains only VM control state; variables and
// ABI registers remain owned by PmBasicRuntime and therefore survive script
// transitions as they do in the original process.
struct RuntimeContext {
    std::string scriptName;
    std::size_t instruction{};
    std::size_t inlineCommand{};
    std::vector<std::size_t> returnStack;
    std::vector<std::size_t> returnInlineStack;
    PmBasicPendingSourceCall pendingSourceCall;
    bool active{};
};

struct RuntimeResult {
    enum class StopReason {
        FirstNativeCall,
        ScriptLoad,
        EndOfScript,
        StepLimit,
        UnsupportedStatement,
        // PC-98 LINEALZE rejected the source line before execution;
        // BBCOMPLIN records TAG_NOTCOM and returns AX=1. This is distinct
        // from an unsupported native/runtime failure.
        NotCompiledLine,
    };

    StopReason reason{StopReason::EndOfScript};
    std::size_t steps{};
    std::size_t nativeCallCount{};
    // Legacy diagnostic fields for backward-compatible checkpoints. New
    // unsupported constructs stop execution; they are never skipped.
    std::size_t recoveredErrorCount{};
    std::optional<PmSourceLocation> recoveredErrorAt;
    std::string recoveredError;
    std::optional<NativeCallTrace> nativeCall;
    std::optional<PmSourceLocation> stoppedAt;
    std::vector<std::string> loadTargets;
    std::string detail;
};

struct PmBasicStringPointer {
    std::string base;
    std::int32_t offset{};
};

class PmBasicRuntime {
public:
    explicit PmBasicRuntime(NativeApi* nativeApi = nullptr);

    RuntimeResult runUntilNative(const PmScript& script,
                                 std::size_t maxSteps = 100000);

    // Execute native calls through NativeApi and continue until a LOAD,
    // RET/END, unsupported statement, or the step limit.  This is the modern
    // host execution path; runUntilNative remains available for diagnostics.
    RuntimeResult run(const PmScript& script, std::size_t maxSteps = 100000);

    // Continue a host-owned execution context.  The first call for a script
    // starts at instruction zero; a native with abi.yield=true returns here
    // and the next call resumes at the following statement.  A LOAD boundary
    // ends the current context so the caller can load the requested script(s)
    // and call resume() with the next document.
    RuntimeResult resume(const PmScript& script, std::size_t maxSteps = 100000);

    void resetContext() noexcept;
    // Start one successful source LOAD lifetime: locals and declarations are
    // fresh while process-global words and their backing bytes remain intact.
    void beginSourceLoad();
    // Clear the process-wide VM data as well as the instruction context.
    // Starting a new retail session must not inherit event flags, counters,
    // or string buffers from a previous run.
    void resetState() noexcept;
    bool contextActive() const noexcept { return context_.active; }
    const RuntimeContext& context() const noexcept { return context_; }
    // True while a source CALL frame for the named local label is active.
    // This is derived from PM-BASIC's return stack, not from presentation data.
    // Exact uppercase source symbol, allocated for the current LOAD only.
    bool hasSourceLocal(std::string_view name) const {
        return localSymbols_.contains(std::string(name));
    }
    bool hasActiveLocalCall(const PmScript& script,
                            std::string_view label) const;

    std::int32_t variable(const std::string& name) const;
    void setVariable(std::string name, std::int32_t value);
    const PmBasicGuestMemory& guestMemory() const noexcept { return guestMemory_; }
    // Live common memory bus for source-native and real-mode access.
    void registerGuestWords(std::string name, PmGuestAddress address,
                            std::uint16_t count, PmGuestLifetime lifetime);
    std::string stringVariable(const std::string& name) const;
    void setStringVariable(std::string name, std::string value);
    const std::map<std::string, std::int32_t>& numericVariables() const noexcept {
        return variables_;
    }
    const std::map<std::string, std::string>& stringVariables() const noexcept {
        return stringVariables_;
    }

private:
    friend struct RuntimeParityProbe;
    std::int32_t readOperand(const std::vector<PmToken>& expression,
                             std::size_t& cursor) const;
    std::int32_t evaluate(const std::vector<PmToken>& expression,
                          bool wordDestination = false) const;
    std::string evaluateString(const std::vector<PmToken>& expression) const;
    bool isStringExpression(const std::vector<PmToken>& expression) const;
    bool evaluateCondition(const std::vector<PmToken>& condition) const;
    std::string resolveReference(const std::vector<PmToken>& tokens,
                                 std::size_t begin,
                                 std::size_t end) const;
    void executeAssignment(const PmStatement& statement);
    void executeDeclaration(const PmStatement& statement);
    void executeSourceDeclaration(const PmStatement& statement);
    PmGuestAddress reserveSourceLocalBytes(std::size_t bytes);
    std::optional<PmGuestAddress> registerSourceLocalWords(const std::string& name,
                                            std::uint16_t count);
    void allocateSourceStringStack(const std::string& target, std::string_view value);
    PmGuestAddress allocateSourceDefinitionString(std::string_view value);
    void assignSourceStringLiteral(const std::string& name,
                                   std::string value);
    void prepareSourceLine(const PmScript& script,
                           const PmStatement& current);
    void writeStringVariable(std::string name, std::string value);
    std::uint16_t ensureSourceStringAddress(const std::string& name);
    std::optional<std::pair<std::string, std::size_t>>
    sourceStringLocation(std::uint16_t address) const;
    std::string readSourceGuestString(std::uint16_t address) const;
    void writeSourceGuestString(std::uint16_t address, std::string value);
    void setStringPointer(std::string name, std::string base,
                          std::int32_t offset);
    void setNumericValue(std::string name, std::int32_t value);
    void activatePlatform(ScriptPlatform platform);
    bool adjustStringPointer(const std::string& name, std::int32_t delta);
    std::optional<PmBasicStringPointer> stringPointerFor(
        const std::string& name) const;
    std::optional<PmBasicStringPointer> evaluateStringPointer(
        const std::vector<PmToken>& expression) const;
    void bindSourceArguments(
        const std::vector<std::vector<PmToken>>& arguments);
    std::optional<std::pair<std::string, std::int64_t>> resolveStringStorage(
        const std::string& name) const;
    NativeCallTrace makeNativeCall(
        const std::string& name,
        const std::vector<std::vector<PmToken>>& arguments,
        const PmSourceLocation& location,
        bool bindArguments = true);
    void bindLocalArguments(const std::vector<std::vector<PmToken>>& arguments);
    std::vector<std::string> resolveLoadTargets(
        const std::vector<std::vector<PmToken>>& arguments);
    void syncAbiVariables();
    RuntimeResult runInternal(const PmScript& script,
                              std::size_t maxSteps,
                              bool stopOnNative,
                              RuntimeContext* context);

    NativeApi* nativeApi_{};
    PmBasicGuestMemory guestMemory_;
    std::optional<ScriptPlatform> platform_;
    std::map<std::string, std::int32_t> variables_;
    std::map<std::string, std::string> stringVariables_;
    std::map<std::string, PmBasicStringPointer> stringPointers_;
    std::set<std::string> localSymbols_;
    std::set<std::pair<std::string, std::size_t>> preparedSourceLines_;
    // Compile-time local address (0..65535), or -1 for native fallback.
    std::map<std::string, std::int32_t> compiledTextTargets_;
    // Sparse projection of the TEXT segment TAG_NOTCOM marker, keyed by physical line.
    std::set<std::string> notCompiledSourceLines_;
    PmBasicAbiState abiState_{};
    RuntimeContext context_{};
};

std::string toString(RuntimeResult::StopReason reason);

} // namespace pm2
