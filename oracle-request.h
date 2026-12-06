#pragma once

#include <cstdint>

inline constexpr wchar_t oracleMessage[] = L"ForgeTax.Trainer.Oracle.27180956.StrikeProtection";
inline constexpr std::uintptr_t oracleCookie = 0x46544F52;

enum class OracleReply : std::int32_t {
    waiting, ready, noSword, busy, invalidRoom, invalidOdds, invalidBuild, unavailable
};

struct OracleRequest {
    std::uintptr_t room;
    std::uintptr_t campaign;
    std::int32_t sword;
    std::int32_t strike;
    std::int32_t outcome;
    OracleReply reply;
    std::int32_t damageReduction;
    std::int32_t damageBefore;
    std::int32_t damageAfter;
    bool protectionOnly;
};
