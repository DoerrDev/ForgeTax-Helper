#pragma once

#include <cstdint>
#include <atomic>
#include <array>
#include <iosfwd>
#include <string>

struct OracleState {
    std::int32_t charges = -1;
    std::int32_t sword = 0;
    std::int32_t strike = 0;
    std::int32_t outcome = -1;
};

struct CashResult {
    double before = 0;
    double after = 0;
    OracleState oracle;
};

struct OracleWatch {
    std::uint32_t pid = 0;
    std::uint64_t started = 0;
    std::uintptr_t roomClass = 0;
    std::uintptr_t room = 0;
    std::uintptr_t campaign = 0;
    std::uintptr_t sword = 0;
    std::array<std::int32_t, 2> lastStrike{};
    bool predicted = false;
    std::uint64_t retryPrediction = 0;
    std::uint64_t protectionRenewal = 0;
};

CashResult pollOracle(OracleWatch& watch, const std::atomic_bool& enabled, int damageReduction);
std::int64_t amount(const std::wstring& text);
CashResult operate(const std::int64_t* newValue, std::wostream& log, bool add = false,
                   const std::int32_t* newCharges = nullptr, bool predict = false,
                   int damageReduction = 0);

