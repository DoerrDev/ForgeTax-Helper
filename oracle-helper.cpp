#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "oracle-request.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cwchar>

namespace {
using Address = std::uintptr_t;
using Odds = std::array<std::int32_t, 5>;
using Tickets = std::array<double, 5>;
constexpr Odds reduceDamage(Odds odds, int percent) {
    const int destruction = odds[0] * (100 - percent) / 100;
    const int damage = odds[1] * (100 - percent) / 100;
    odds[2] += odds[0] + odds[1] - destruction - damage;
    odds[0] = destruction;
    odds[1] = damage;
    return odds;
}

constexpr Odds sampleOdds{300, 100, 200, 350, 50};
constexpr auto halfDamage = reduceDamage(sampleOdds, 50);
constexpr auto noDamage = reduceDamage(sampleOdds, 100);
static_assert(halfDamage[0] == 150 && halfDamage[1] == 50 && halfDamage[2] == 400);
static_assert(noDamage[0] == 0 && noDamage[1] == 0 && noDamage[2] == 600
              && noDamage[3] == 350 && noDamage[4] == 50);
constexpr Address lookupBranch = 0x2F3D6D;
constexpr std::array<unsigned char, 6> original{0x0F, 0x84, 0x63, 0x01, 0x00, 0x00};
constexpr std::array<unsigned char, 6> enabled{0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00};

template<class T>
T& field(Address object, Address offset) {
    return *reinterpret_cast<T*>(object + offset);
}

template<class Result, class... Args>
Result call(Address base, Address rva, Args... args) {
    return reinterpret_cast<Result(*)(Args...)>(base + rva)(args...);
}

bool named(Address object, const char* expected) {
    return object && std::strcmp(field<const char*>(field<Address>(object, 0), 0x10), expected) == 0;
}

bool replaceCode(Address address, const std::array<unsigned char, 6>& before,
                 const std::array<unsigned char, 6>& after) {
    auto* memory = reinterpret_cast<void*>(address);
    if (std::memcmp(memory, before.data(), before.size()) != 0) return false;
    DWORD old = 0;
    if (!VirtualProtect(memory, before.size(), PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(memory, after.data(), after.size());
    FlushInstructionCache(GetCurrentProcess(), memory, before.size());
    DWORD ignored = 0;
    VirtualProtect(memory, before.size(), old, &ignored);
    return true;
}

constexpr Address strikeResult = 0x40E498;
constexpr std::array<unsigned char, 6> strikeOriginal{0x89, 0x87, 0x88, 0, 0, 0};
struct StrikeProtection {
    Address site = 0;
    unsigned char* code = nullptr;
    std::array<unsigned char, 6> jump{};
    UINT_PTR timer = 0;
    ULONGLONG renewed = 0;
};
StrikeProtection protection;

void removeProtection() {
    if (!protection.timer || !replaceCode(protection.site, protection.jump, strikeOriginal)) return;
    KillTimer(nullptr, protection.timer);
    VirtualFree(protection.code, 0, MEM_RELEASE);
    protection = {};
}

void CALLBACK expireProtection(HWND, UINT, UINT_PTR timer, DWORD) {
    if (protection.timer == timer && GetTickCount64() - protection.renewed >= 2500)
        removeProtection();
}

bool setProtection(Address base, bool on) {
    if (!on) {
        removeProtection();
        return !protection.timer;
    }
    if (protection.timer) {
        protection.renewed = GetTickCount64();
        return true;
    }
    HMODULE helper = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&expireProtection), &helper))
        return false;

    const auto site = base + strikeResult;
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const Address granularity = info.dwAllocationGranularity;
    const Address aligned = site & ~(granularity - 1);
    unsigned char* code = nullptr;
    for (Address distance = granularity; distance < 0x70000000 && !code; distance += granularity) {
        code = static_cast<unsigned char*>(VirtualAlloc(reinterpret_cast<void*>(aligned + distance),
            4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    }
    if (!code) return false;

    // For the resolved roll, convert destruction (0) and damage (1) into hold (2).
    // Replay the displaced store and return directly to the strike coroutine.
    unsigned char stub[]{0x83, 0xF8, 0x01, 0x77, 0x05, 0xB8, 0x02, 0, 0, 0,
                         0x89, 0x87, 0x88, 0, 0, 0, 0xE9, 0, 0, 0, 0};
    const auto back = static_cast<std::int32_t>((site + 6) - (reinterpret_cast<Address>(code) + sizeof(stub)));
    std::memcpy(stub + 17, &back, sizeof(back));
    std::memcpy(code, stub, sizeof(stub));
    DWORD old = 0;
    if (!VirtualProtect(code, 4096, PAGE_EXECUTE_READ, &old)) {
        VirtualFree(code, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), code, sizeof(stub));
    std::array<unsigned char, 6> jump{0xE9, 0, 0, 0, 0, 0x90};
    const auto forward = static_cast<std::int32_t>(reinterpret_cast<Address>(code) - (site + 5));
    std::memcpy(jump.data() + 1, &forward, sizeof(forward));
    const auto timer = SetTimer(nullptr, 0, 250, &expireProtection);
    if (!timer || !replaceCode(site, strikeOriginal, jump)) {
        if (timer) KillTimer(nullptr, timer);
        VirtualFree(code, 0, MEM_RELEASE);
        return false;
    }
    protection = {site, code, jump, timer, GetTickCount64()};
    return true;
}

struct Armed {
    Address base = 0;
    Address campaign = 0;
    Address record = 0;
    Address sword = 0;
    std::int32_t strike = 0;
    UINT_PTR timer = 0;
    Address roomHandle = 0;
};

Armed armed;

template<class Result, class... Args>
auto exportFunction(Address base, const char* name) {
    const auto raw = GetProcAddress(reinterpret_cast<HMODULE>(base), name);
    Result (*function)(Args...) = nullptr;
    static_assert(sizeof(function) == sizeof(raw));
    std::memcpy(&function, &raw, sizeof(function));
    return function;
}

bool contains(Address list, Address record) {
    if (!list) return false;
    const auto items = field<Address>(list, 0x10);
    const auto count = field<std::int32_t>(list, 0x18);
    if (!items || count < 0 || count > 512 || static_cast<Address>(count) > field<Address>(items, 0x18))
        return false;
    const auto* first = &field<Address>(items, 0x20);
    return std::find(first, first + count, record) != first + count;
}

void CALLBACK expire(HWND, UINT, UINT_PTR timer, DWORD) {
    if (!armed.timer || timer != armed.timer) return;
    const auto get = exportFunction<Address, Address>(armed.base, "il2cpp_gchandle_get_target");
    const auto room = get(armed.roomHandle);
    if (room && field<Address>(room, 0x10) && field<Address>(room, 0xF0) == armed.campaign
        && field<Address>(room, 0x408) == armed.sword
        && contains(field<Address>(armed.campaign, 0x228), armed.record))
        return;
    const auto* gate = reinterpret_cast<const void*>(armed.base + lookupBranch);
    if (std::memcmp(gate, original.data(), original.size()) != 0
        && !replaceCode(armed.base + lookupBranch, enabled, original))
        return;
    KillTimer(nullptr, armed.timer);
    exportFunction<void, Address>(armed.base, "il2cpp_gchandle_free")(armed.roomHandle);
    armed = {};
}

bool prepareLookup(Address base, Address room, Address campaign, Address sword) {
    if (armed.timer) return false;
    const auto root = exportFunction<Address, Address, bool>(base, "il2cpp_gchandle_new");
    const auto unroot = exportFunction<void, Address>(base, "il2cpp_gchandle_free");
    if (!root || !unroot || !exportFunction<Address, Address>(base, "il2cpp_gchandle_get_target"))
        return false;
    HMODULE helper = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&expire), &helper))
        return false;
    const auto handle = root(room, false);
    if (!handle) return false;
    const UINT_PTR timer = SetTimer(nullptr, 0, 250, &expire);
    if (!timer) {
        unroot(handle);
        return false;
    }
    if (!replaceCode(base + lookupBranch, original, enabled)) {
        KillTimer(nullptr, timer);
        unroot(handle);
        return false;
    }
    armed = {base, campaign, 0, sword, field<std::int32_t>(sword, 0x28), timer, handle};
    return true;
}

OracleReply generate(OracleRequest& request) {
    if (request.damageReduction < 0 || request.damageReduction > 100)
        return OracleReply::invalidOdds;
    const auto base = reinterpret_cast<Address>(GetModuleHandleW(L"GameAssembly.dll"));
    if (!base) return OracleReply::invalidBuild;
    if (request.protectionOnly)
        return setProtection(base, request.damageReduction == 100) ? OracleReply::ready : OracleReply::invalidBuild;
    const auto room = request.room;
    const auto campaign = request.campaign;
    if (!named(room, "GPT6ForgeRoom") || field<Address>(room, 0xF0) != campaign
        || !named(campaign, "ForgeCampaign"))
        return OracleReply::invalidRoom;

    const auto sword = field<Address>(room, 0x408);
    const auto balance = field<Address>(room, 0x2F8);
    if (!named(sword, "GPT6Sword") || field<bool>(sword, 0x69) || !balance)
        return OracleReply::noSword;
    if (field<bool>(room, 0x450) || field<bool>(room, 0x128) || field<bool>(room, 0x365)
        || field<bool>(room, 0x178) || field<bool>(room, 0x4F0)
        || call<bool>(base, 0x2FB940, room, 0))
        return OracleReply::busy;

    const auto strike = field<std::int32_t>(sword, 0x28);
    const auto serial = field<std::int32_t>(sword, 0x24);
    if (strike < 0 || strike >= 1000000
        || field<std::int32_t>(sword, 0x50) >= call<int>(base, 0x4F1F80, balance, 0))
        return OracleReply::noSword;
    if (armed.timer) expire(nullptr, 0, armed.timer, 0);
    if (armed.timer && (armed.campaign != campaign || armed.sword != sword || armed.strike != strike))
        return OracleReply::busy;

    Odds odds{};
    call<Address>(base, 0x2E4E00, &odds, room, sword, 0);
    int total = 0;
    for (int weight : odds) {
        if (weight < 0 || weight > 1000) return OracleReply::invalidOdds;
        total += weight;
    }
    if (total != 1000) return OracleReply::invalidOdds;
    const auto ticketTarget = field<Address>(room, 0x180);
    if (!ticketTarget) return OracleReply::invalidOdds;
    const bool fever = call<bool>(base, 0x2FA580, room, 0);
    call<void>(base, 0x4F44B0, sword, campaign, fever, ticketTarget, Address{});
    const auto ticketArray = field<Address>(room, 0x180);
    if (ticketArray != ticketTarget || field<Address>(ticketArray, 0x18) != 5
        || std::any_of(field<Tickets>(ticketArray, 0x20).begin(), field<Tickets>(ticketArray, 0x20).end(),
                       [](double ticket) { return !std::isfinite(ticket); }))
        return OracleReply::invalidOdds;

    auto list = call<Address>(base, 0x4BBC10, campaign, 0);
    if (!list) return OracleReply::unavailable;
    const auto items = field<Address>(list, 0x10);
    const int count = field<int>(list, 0x18);
    if (!items || count < 0 || count >= 512 || static_cast<Address>(count) > field<Address>(items, 0x18))
        return OracleReply::unavailable;

    Address previous = 0;
    int previousIndex = 0;
    for (int i = 0; i < count; ++i) {
        const auto candidate = field<Address>(items, 0x20 + sizeof(Address) * static_cast<Address>(i));
        if (!named(candidate, "ForgeOraclePrediction") || field<int>(candidate, 0x10) != serial) continue;
        previous = candidate;
        previousIndex = i;
        break;
    }

    const auto verified = previous && call<bool>(base, 0x315FD0, previous, sword, &odds, ticketArray, Address{});
    const auto oldOutcome = verified ? field<int>(previous, 0x18) : -1;
    if (oldOutcome >= 0 && oldOutcome <= 4) {
        if (!armed.timer && !prepareLookup(base, room, campaign, sword)) return OracleReply::invalidBuild;
        armed.record = previous;
        request.sword = serial;
        request.strike = strike + 1;
        request.outcome = oldOutcome;
        return OracleReply::ready;
    }

    // These are the same metadata slots the native oracle path initializes.
    for (Address slot : {0x1959308, 0x1949DD8, 0x1950A78})
        call<void>(base, 0x215980, base + slot);
    const auto predictionClass = field<Address>(base, 0x1959308);
    const auto oddsClass = field<Address>(base, 0x1949DD8);
    const auto method = field<Address>(base, 0x1950A78);
    if (!predictionClass || !oddsClass || !method
        || std::strcmp(field<const char*>(predictionClass, 0x10), "ForgeOraclePrediction") != 0
        || std::strcmp(field<const char*>(oddsClass, 0x10), "Int32[]") != 0)
        return OracleReply::invalidBuild;
    const auto record = call<Address>(base, 0x215DF0, predictionClass);
    if (!record) return OracleReply::unavailable;
    call<void>(base, 0x2BFD20, record, 0);
    const auto weights = call<Address>(base, 0x214C50, oddsClass, Address{5});
    const auto tickets = call<Address>(base, 0xBBA570, ticketArray, 0);
    if (!weights || !tickets) return OracleReply::unavailable;
    field<int>(record, 0x10) = serial;
    field<int>(record, 0x14) = strike;
    field<Odds>(weights, 0x20) = odds;
    field<Address>(record, 0x20) = weights;
    field<Address>(record, 0x28) = tickets;
    call<void>(base, 0x214AE0, record + 0x20, weights);
    call<void>(base, 0x214AE0, record + 0x28, tickets);

    if (!armed.timer && !prepareLookup(base, room, campaign, sword)) return OracleReply::invalidBuild;
    const auto random = call<int>(base, 0x11BFFB0, 0, 1000, 0);
    // Retain the original weights on the record for the game's validity check.
    auto drawOdds = reduceDamage(odds, request.damageReduction);
    request.damageBefore = odds[0] + odds[1];
    request.damageAfter = drawOdds[0] + drawOdds[1];
    const auto outcome = call<int>(base, 0x523280, &drawOdds, random, 0);
    field<int>(record, 0x18) = outcome;
    ++field<unsigned>(list, 0x1C);
    if (previous || static_cast<Address>(count) < field<Address>(items, 0x18)) {
        const auto index = previous ? previousIndex : count;
        const auto entry = items + 0x20 + sizeof(Address) * static_cast<Address>(index);
        field<Address>(entry, 0) = record;
        call<void>(base, 0x214AE0, entry, record);
        if (!previous) ++field<int>(list, 0x18);
    } else {
        const auto resize = field<Address>(field<Address>(field<Address>(method, 0x20), 0xA8), 0x70);
        call<void>(base, 0x929F80, list, record, resize);
    }
    armed.record = record;
    request.sword = serial;
    request.strike = strike + 1;
    request.outcome = outcome;
    return OracleReply::ready;
}

void serve() {
    wchar_t mapName[80]{};
    swprintf_s(mapName, L"Local\\ForgeTaxOracle.%lu", GetCurrentProcessId());
    HANDLE map = OpenFileMappingW(FILE_MAP_WRITE, FALSE, mapName);
    if (!map) return;
    auto* request = static_cast<OracleRequest*>(MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, sizeof(OracleRequest)));
    if (request) {
        if (request->reply == OracleReply::waiting) request->reply = generate(*request);
        UnmapViewOfFile(request);
    }
    CloseHandle(map);
}
} // namespace

extern "C" __declspec(dllexport) LRESULT CALLBACK ForgeOracleHook(int code, WPARAM wparam, LPARAM lparam) {
    if (code == HC_ACTION) {
        const auto& message = *reinterpret_cast<const CWPSTRUCT*>(lparam);
        if (message.wParam == oracleCookie && message.message == RegisterWindowMessageW(oracleMessage)) serve();
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}
