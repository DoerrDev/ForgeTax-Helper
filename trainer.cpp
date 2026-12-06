#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include "trainer.h"
#include "i18n.h"
#include "oracle-request.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <sstream>
#include <iterator>
#include <iomanip>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {
static_assert(sizeof(void*) == 8, "Build the x64 target");
using Address = std::uintptr_t;
namespace fs = std::filesystem;

constexpr wchar_t game[] = L"ForgeTax.exe";
constexpr wchar_t assembly[] = L"GameAssembly.dll";
constexpr char buildHash[] = "e706664bc1476637b7c8e28bc4fbdb184a2ee51f24c851d4329986739edf4162";
constexpr std::int64_t maxAmount = 999999999;

// RIP-relative load of the GPT6ForgeRoom class slot, followed by a static-field store.
constexpr unsigned char roomPattern[] = {
    0x48, 0x8B, 0x05, 0xD0, 0xC8, 0x65, 0x01, 0x48, 0x8B, 0xD3,
    0x48, 0x8B, 0x88, 0xA0, 0x00, 0x00, 0x00, 0x48, 0x89, 0x19,
    0x48, 0x8B, 0x0D, 0xBC, 0xC8, 0x65, 0x01
};
constexpr Address roomCampaignOffset = 0xF0;
constexpr Address campaignWalletOffset = 0x128;
constexpr Address campaignChargesOffset = 0x220;
constexpr Address campaignPredictionsOffset = 0x228;
constexpr Address roomAnvilSwordOffset = 0x408;
struct Handle {
    HANDLE value;
    explicit Handle(HANDLE handle) : value(handle) {}
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};

template<class T>
bool read(HANDLE process, Address address, T& value) {
    SIZE_T bytes = 0;
    return ReadProcessMemory(process, reinterpret_cast<LPCVOID>(address),
                             &value, sizeof(value), &bytes) && bytes == sizeof(value);
}

std::string sha256(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    std::vector<unsigned char> data((std::istreambuf_iterator<char>(file)), {});
    if (file.bad() || data.empty() || data.size() > std::numeric_limits<ULONG>::max()) return {};

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return {};
    std::array<unsigned char, 32> hash{};
    const NTSTATUS status = BCryptHash(algorithm, nullptr, 0,
        data.data(), static_cast<ULONG>(data.size()),
        hash.data(), static_cast<ULONG>(hash.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0) return {};

    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (unsigned char byte : hash) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

DWORD findGame() {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!snapshot || !Process32FirstW(snapshot.value, &entry))
        throw L"无法枚举进程。";

    DWORD pid = 0;
    do {
        if (_wcsicmp(entry.szExeFile, game) != 0) continue;
        if (pid) throw L"找到多个游戏进程，请只保留一个。";
        pid = entry.th32ProcessID;
    } while (Process32NextW(snapshot.value, &entry));

    if (!pid) throw L"请启动《ForgeTax》并载入存档。";
    return pid;
}

MODULEENTRY32W findAssembly(DWORD pid) {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid));
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!snapshot || !Module32FirstW(snapshot.value, &entry))
        throw L"无法枚举 ForgeTax 模块。";

    fs::path exe;
    MODULEENTRY32W module{};
    do {
        if (_wcsicmp(entry.szModule, game) == 0) exe = entry.szExePath;
        if (_wcsicmp(entry.szModule, assembly) == 0) module = entry;
    } while (Module32NextW(snapshot.value, &entry));
    if (exe.empty() || !module.modBaseAddr) throw L"ForgeTax 游戏模块尚未加载。";
    const auto expected = exe.parent_path() / assembly;
    if (_wcsicmp(expected.c_str(), module.szExePath) != 0
        || sha256(module.szExePath) != buildHash)
        throw L"当前 GameAssembly.dll 与支持的 Steam 构建 27180956 不符。";
    return module;
}

bool readBytes(HANDLE process, Address address, void* buffer, SIZE_T size) {
    SIZE_T bytes = 0;
    return ReadProcessMemory(process, reinterpret_cast<LPCVOID>(address), buffer, size, &bytes)
        && bytes == size;
}

Address findRoomClassSlot(HANDLE process, const MODULEENTRY32W& module, std::wostream& log) {
    const Address base = reinterpret_cast<Address>(module.modBaseAddr);
    const Address end = base + module.modBaseSize;
    Address instruction = 0;
    unsigned count = 0;
    for (Address cursor = base; cursor < end;) {
        MEMORY_BASIC_INFORMATION page{};
        if (!VirtualQueryEx(process, reinterpret_cast<LPCVOID>(cursor), &page, sizeof(page)))
            throw L"无法读取 GameAssembly.dll 的内存分区。";
        const Address next = std::min(end, reinterpret_cast<Address>(page.BaseAddress) + page.RegionSize);
        if (page.State == MEM_COMMIT && (page.Protect & 0xFF) == PAGE_EXECUTE_READ
            && !(page.Protect & PAGE_GUARD)) {
            std::vector<unsigned char> bytes(next - cursor);
            if (!readBytes(process, cursor, bytes.data(), bytes.size()))
                throw L"无法扫描 GameAssembly.dll 的代码。";
            auto match = bytes.begin();
            while ((match = std::search(match, bytes.end(), std::begin(roomPattern),
                                        std::end(roomPattern))) != bytes.end()) {
                instruction = cursor + static_cast<Address>(match - bytes.begin());
                ++count;
                ++match;
            }
        }
        cursor = next;
    }
    log << tr(L"AOB 匹配数 ") << count << L'\n';
    if (!count) throw L"未找到 ForgeTax 特征码。";
    if (count != 1) throw L"ForgeTax 特征码匹配不唯一。";

    std::int32_t displacement = 0;
    if (!read(process, instruction + 3, displacement)) throw L"无法读取特征码地址。";
    const Address slot = static_cast<Address>(static_cast<std::int64_t>(instruction) + 7 + displacement);
    if (slot < base || slot > end - sizeof(Address)) throw L"房间类型地址校验失败。";
    return slot;
}

template<std::size_t N>
bool className(HANDLE process, Address klass, const char (&expected)[N]) {
    Address name = 0;
    std::array<char, N> text{};
    return klass && read(process, klass + 0x10, name) && read(process, name, text)
        && std::memcmp(text.data(), expected, N) == 0;
}

struct Wallet {
    Address room = 0;
    Address campaign = 0;
    Address address = 0;
    double value = 0;
};

Wallet readWallet(HANDLE process, Address room, Address roomClass) {
    Address actualClass = 0, nativeObject = 0, campaign = 0, campaignClass = 0;
    double value = 0, startValue = 0;
    if (!read(process, room, actualClass) || actualClass != roomClass
        || !read(process, room + 0x10, nativeObject) || !nativeObject
        || !read(process, room + roomCampaignOffset, campaign) || !campaign
        || !read(process, campaign, campaignClass) || !className(process, campaignClass, "ForgeCampaign")
        || !read(process, campaign + campaignWalletOffset, value) || !std::isfinite(value)
        || !read(process, campaign + campaignWalletOffset + sizeof(double), startValue)
        || !std::isfinite(startValue))
        return {};
    return {room, campaign, campaign + campaignWalletOffset, value};
}

Wallet findWallet(HANDLE process, Address roomClass, std::wostream& log) {
    constexpr SIZE_T chunkSize = 4 * 1024 * 1024;
    std::vector<Address> buffer(chunkSize / sizeof(Address));
    Wallet result;
    unsigned count = 0;
    MEMORY_BASIC_INFORMATION page{};
    for (Address cursor = 0; VirtualQueryEx(process, reinterpret_cast<LPCVOID>(cursor),
                                           &page, sizeof(page));) {
        const Address base = reinterpret_cast<Address>(page.BaseAddress);
        const Address end = base + page.RegionSize;
        cursor = end;
        if (page.State != MEM_COMMIT || page.Type != MEM_PRIVATE
            || (page.Protect & 0xFF) != PAGE_READWRITE || (page.Protect & PAGE_GUARD))
            continue;
        for (Address block = base; block < end; block += chunkSize) {
            const SIZE_T size = std::min(chunkSize, end - block);
            if (!readBytes(process, block, buffer.data(), size)) continue;
            const auto stop = buffer.begin() + static_cast<std::ptrdiff_t>(size / sizeof(Address));
            for (auto it = std::find(buffer.begin(), stop, roomClass); it != stop;
                 it = std::find(it + 1, stop, roomClass)) {
                const Address room = block + static_cast<Address>(it - buffer.begin()) * sizeof(Address);
                const Wallet candidate = readWallet(process, room, roomClass);
                if (candidate.address && candidate.address != result.address) {
                    result = candidate;
                    ++count;
                }
            }
        }
    }
    log << tr(L"有效房间匹配数 ") << count << L'\n';
    if (!count) throw L"未找到有效的金币字段，请先进入存档。";
    if (count != 1) throw L"找到多个可能的当前金币字段。";
    return result;
}

OracleState readOracle(HANDLE process, const Wallet& wallet) {
    OracleState state;
    if (!read(process, wallet.campaign + campaignChargesOffset, state.charges)
        || state.charges < 0 || state.charges > 7)
        return {};

    Address sword = 0, klass = 0, list = 0, items = 0;
    std::int32_t count = 0, version = 0;
    std::array<std::int32_t, 2> swordKey{};
    if (!read(process, wallet.room + roomAnvilSwordOffset, sword) || !sword
        || !read(process, sword, klass) || !className(process, klass, "GPT6Sword")
        || !read(process, sword + 0x24, swordKey) || swordKey[1] < 0
        || swordKey[1] == std::numeric_limits<std::int32_t>::max()
        || !read(process, wallet.campaign + campaignPredictionsOffset, list) || !list
        || !read(process, list + 0x10, items) || !items
        || !read(process, list + 0x18, count) || count < 0 || count > 512
        || !read(process, list + 0x1C, version))
        return state;

    Address capacity = 0;
    if (!read(process, items + 0x18, capacity) || static_cast<Address>(count) > capacity) return state;
    for (std::int32_t i = 0; i < count; ++i) {
        Address record = 0;
        std::array<std::int32_t, 3> data{};
        if (!read(process, items + 0x20 + sizeof(Address) * static_cast<Address>(i), record)
            || !record || !read(process, record, klass)
            || !className(process, klass, "ForgeOraclePrediction")
            || !read(process, record + 0x10, data)
            || data[0] != swordKey[0] || data[1] != swordKey[1]
            || data[2] < 0 || data[2] > 4)
            continue;
        Address currentSword = 0;
        std::int32_t currentVersion = 0;
        std::array<std::int32_t, 2> currentKey{};
        if (!read(process, wallet.room + roomAnvilSwordOffset, currentSword) || currentSword != sword
            || !read(process, sword + 0x24, currentKey) || currentKey != swordKey
            || !read(process, list + 0x1C, currentVersion) || currentVersion != version)
            return state;
        state.sword = data[0];
        state.strike = data[1] + 1;
        state.outcome = data[2];
        break;
    }
    return state;
}

struct GameWindow {
    DWORD pid;
    HWND hwnd = nullptr;
};

BOOL CALLBACK findGameWindow(HWND hwnd, LPARAM parameter) {
    auto& window = *reinterpret_cast<GameWindow*>(parameter);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    wchar_t classNameBuffer[32]{};
    if (pid != window.pid || !GetClassNameW(hwnd, classNameBuffer, 32)
        || std::wcscmp(classNameBuffer, L"UnityWndClass") != 0)
        return TRUE;
    window.hwnd = hwnd;
    return FALSE;
}

fs::path oracleHelper(DWORD pid) {
    const auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));
    const auto loaded = resource ? LoadResource(nullptr, resource) : nullptr;
    const auto* data = loaded ? static_cast<const char*>(LockResource(loaded)) : nullptr;
    const auto size = resource ? SizeofResource(nullptr, resource) : 0;
    if (!data || !size) throw L"预言组件缺失，请重新构建修改器。";
    const std::string_view contents(data, size);
    std::uint32_t fingerprint = 2166136261u;
    for (unsigned char byte : contents) fingerprint = (fingerprint ^ byte) * 16777619u;
    const auto path = fs::temp_directory_path() / (L"ForgeTaxOracle-27180956-" + std::to_wstring(pid)
                                                   + L"-" + std::to_wstring(fingerprint) + L".dll");
    if (fs::exists(path)) {
        std::ifstream file(path, std::ios::binary);
        const std::string installed((std::istreambuf_iterator<char>(file)), {});
        if (installed == contents) return path;
        throw L"游戏载入了其他版本的预言组件，请重启游戏。";
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(data, size);
    file.close();
    if (!file) throw L"无法提取预言组件。";
    return path;
}

OracleRequest requestPrediction(DWORD pid, const Wallet& wallet, int damageReduction,
                                bool protectionOnly = false, bool allowWaiting = false) {
    GameWindow window{pid};
    EnumWindows(findGameWindow, reinterpret_cast<LPARAM>(&window));
    if (!window.hwnd) throw L"未找到 ForgeTax 游戏窗口。";
    const DWORD thread = GetWindowThreadProcessId(window.hwnd, nullptr);
    const auto name = L"Local\\ForgeTaxOracle." + std::to_wstring(pid);
    Handle mapping(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                     sizeof(OracleRequest), name.c_str()));
    if (!mapping || GetLastError() == ERROR_ALREADY_EXISTS)
        throw L"已有预言请求正在处理。";
    const auto helper = LoadLibraryW(oracleHelper(pid).c_str());
    if (!helper) throw L"无法加载预言组件。";
    const auto symbol = GetProcAddress(helper, "ForgeOracleHook");
    HOOKPROC callback = nullptr;
    static_assert(sizeof(callback) == sizeof(symbol));
    std::memcpy(&callback, &symbol, sizeof(callback));
    const auto hook = callback ? SetWindowsHookExW(WH_CALLWNDPROC, callback, helper, thread) : nullptr;
    auto* view = hook ? static_cast<OracleRequest*>(MapViewOfFile(mapping.value, FILE_MAP_WRITE, 0, 0,
                                                                sizeof(OracleRequest))) : nullptr;
    OracleRequest result{};
    if (view) {
        *view = {wallet.room, wallet.campaign, 0, 0, -1, OracleReply::waiting, damageReduction, -1, -1, protectionOnly};
        DWORD_PTR ignored = 0;
        const auto message = RegisterWindowMessageW(oracleMessage);
        if (message && SendMessageTimeoutW(window.hwnd, message, oracleCookie, 0,
                                          SMTO_ABORTIFHUNG | SMTO_BLOCK, 5000, &ignored))
            result = *view;
        UnmapViewOfFile(view);
    }
    if (hook) UnhookWindowsHookEx(hook);
    FreeLibrary(helper);
    switch (result.reply) {
    case OracleReply::ready: return result;
    case OracleReply::noSword:
        if (allowWaiting) return result;
        throw L"请在砧上放一把可继续锻造的剑。";
    case OracleReply::busy:
        if (allowWaiting) return result;
        throw L"请等待当前锻造或预言结束。";
    case OracleReply::invalidRoom: throw L"游戏房间已变化，请重试。";
    case OracleReply::invalidOdds: throw L"当前落锤权重或签数校验失败。";
    case OracleReply::invalidBuild: throw L"原生预言入口校验失败。";
    default: throw L"游戏未响应预言请求。";
    }
}

Address findRoomClass(HANDLE process, DWORD pid, std::wostream& log) {
    const auto module = findAssembly(pid);
    log << L"PID " << pid << tr(L"  Steam 构建 27180956  GameAssembly.dll 0x") << std::hex
        << reinterpret_cast<Address>(module.modBaseAddr) << std::dec << L'\n';
    const Address slot = findRoomClassSlot(process, module, log);
    Address roomClass = 0;
    if (!read(process, slot, roomClass) || !className(process, roomClass, "GPT6ForgeRoom"))
        throw L"房间类型尚未加载，请先进入存档。";
    return roomClass;
}

} // namespace

CashResult pollOracle(OracleWatch& watch, const std::atomic_bool& enabled, int damageReduction) {
    const DWORD pid = findGame();
    Handle process(OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid));
    if (!process) throw L"无法打开 ForgeTax 进程，请检查两端的权限级别。";
    FILETIME started{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process.value, &started, &exited, &kernel, &user))
        throw L"无法核对 ForgeTax 进程身份。";
    const auto processStarted = (static_cast<std::uint64_t>(started.dwHighDateTime) << 32)
                              | started.dwLowDateTime;
    std::wostringstream log;
    if (watch.pid != pid || watch.started != processStarted) {
        watch = {};
        watch.roomClass = findRoomClass(process.value, pid, log);
        watch.pid = pid;
        watch.started = processStarted;
    }
    auto wallet = readWallet(process.value, watch.room, watch.roomClass);
    if (!wallet.address) wallet = findWallet(process.value, watch.roomClass, log);
    if (wallet.room != watch.room || wallet.campaign != watch.campaign) {
        watch.room = wallet.room;
        watch.campaign = wallet.campaign;
        watch.sword = 0;
    }

    const auto now = GetTickCount64();
    if (damageReduction == 100 && now - watch.protectionRenewal >= 700) {
        requestPrediction(pid, wallet, 100, true);
        watch.protectionRenewal = now;
    } else if (damageReduction != 100 && watch.protectionRenewal) {
        requestPrediction(pid, wallet, 0, true);
        watch.protectionRenewal = 0;
    }
    if (!enabled.load()) return {wallet.value, wallet.value, readOracle(process.value, wallet)};

    Address sword = 0;
    Address klass = 0;
    std::uint8_t broken = 0;
    std::array<std::int32_t, 2> strike{};
    if (!read(process.value, wallet.room + roomAnvilSwordOffset, sword) || !sword
        || !read(process.value, sword, klass) || !className(process.value, klass, "GPT6Sword")
        || !read(process.value, sword + 0x69, broken) || broken
        || !read(process.value, sword + 0x24, strike) || strike[1] < 0) {
        watch.sword = 0;
        return {wallet.value, wallet.value, readOracle(process.value, wallet)};
    }
    if (watch.sword != sword || watch.lastStrike != strike) {
        watch.sword = sword;
        watch.lastStrike = strike;
        watch.predicted = false;
        watch.retryPrediction = 0;
    }
    if (!watch.predicted && now >= watch.retryPrediction) {
        bool ready = true;
        for (Address offset : {0x450, 0x128, 0x365, 0x178, 0x4F0}) {
            std::uint8_t flag = 0;
            if (!read(process.value, wallet.room + offset, flag) || flag) {
                ready = false;
                break;
            }
        }
        if (ready && enabled.load()) {
            const auto prediction = requestPrediction(pid, wallet, damageReduction, false, true);
            watch.predicted = prediction.reply == OracleReply::ready
                && prediction.sword == strike[0] && prediction.strike - 1 == strike[1];
            if (prediction.reply == OracleReply::noSword)
                watch.retryPrediction = GetTickCount64() + 700;
        }
    }
    return {wallet.value, wallet.value, readOracle(process.value, wallet)};
}

std::int64_t amount(const std::wstring& text) {
    if (text.empty() || text.size() > 9
        || !std::all_of(text.begin(), text.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
        throw L"请输入 0 至 999999999 的整数。";
    return std::stoll(text);
}

CashResult operate(const std::int64_t* newValue, std::wostream& log, bool add,
                   const std::int32_t* newCharges, bool predict, int damageReduction) {
    if (newCharges && (*newCharges < 1 || *newCharges > 7))
        throw L"充能必须在 1 至 7 之间。";
    const DWORD pid = findGame();
    DWORD access = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ;
    if (newValue || newCharges) access |= PROCESS_VM_OPERATION | PROCESS_VM_WRITE;
    Handle process(OpenProcess(access, FALSE, pid));
    if (!process) throw L"无法打开 ForgeTax 进程，请检查两端的权限级别。";
    const Address roomClass = findRoomClass(process.value, pid, log);
    const Wallet wallet = findWallet(process.value, roomClass, log);
    log << tr(L"金币地址 0x") << std::hex << wallet.address << std::dec << std::setprecision(17)
        << tr(L"  当前金币 ") << wallet.value << L'\n';
    OracleState oracle = readOracle(process.value, wallet);
    if (predict) {
        const auto prediction = requestPrediction(pid, wallet, damageReduction);
        if (prediction.damageBefore >= 0)
            log << tr(L"毁坏及损伤权重 ") << prediction.damageBefore << L" → " << prediction.damageAfter << L" / 1000\n";
        oracle = readOracle(process.value, wallet);
        if (readWallet(process.value, wallet.room, roomClass).campaign != wallet.campaign
            || prediction.sword != oracle.sword || prediction.strike != oracle.strike
            || prediction.outcome != oracle.outcome)
            throw L"预言已生成，当前剑或记录发生了变化。";
    }
    if (newCharges) {
        const Address address = wallet.campaign + campaignChargesOffset;
        std::int32_t current = -1;
        const Wallet checked = readWallet(process.value, wallet.room, roomClass);
        if (oracle.charges < 0 || checked.campaign != wallet.campaign
            || !read(process.value, address, current) || current != oracle.charges)
            throw L"水晶球充能或存档已变化，请刷新。";
        SIZE_T written = 0;
        if (current != *newCharges
            && (!WriteProcessMemory(process.value, reinterpret_cast<LPVOID>(address), newCharges,
                                    sizeof(*newCharges), &written) || written != sizeof(*newCharges)))
            throw L"充能写入失败。";
        oracle = readOracle(process.value, wallet);
        if (readWallet(process.value, wallet.room, roomClass).campaign != wallet.campaign
            || oracle.charges != *newCharges)
            throw L"写入后未能读回预期充能，请刷新。";
        log << tr(L"充能地址 0x") << std::hex << address << std::dec
            << tr(L"  充能 ") << current << L" → " << oracle.charges << L'\n';
    }
    if (oracle.charges >= 0) log << tr(L"水晶球充能 ") << oracle.charges << L"/7\n";
    if (oracle.outcome >= 0)
        log << tr(L"预言 剑 ") << oracle.sword << tr(L"  第 ") << oracle.strike
            << tr(L" 锤  结果 ") << oracle.outcome << L'\n';
    if (!newValue) return {wallet.value, wallet.value, oracle};

    const double target = add ? wallet.value + static_cast<double>(*newValue)
                              : static_cast<double>(*newValue);
    if (*newValue < 0 || *newValue > maxAmount || (add && !*newValue))
        throw L"请输入允许范围内的金币金额。";
    if (!std::isfinite(target) || target < 0 || target > static_cast<double>(maxAmount))
        throw L"应用后的金币必须在 0 至 999999999 之间。";
    const Wallet current = readWallet(process.value, wallet.room, roomClass);
    if (current.address != wallet.address || current.value != wallet.value)
        throw L"金币或存档在操作期间发生变化，请重试。";

    SIZE_T written = 0;
    if (!WriteProcessMemory(process.value, reinterpret_cast<LPVOID>(wallet.address),
                            &target, sizeof(target), &written) || written != sizeof(target))
        throw L"金币写入失败。";
    const Wallet after = readWallet(process.value, wallet.room, roomClass);
    if (after.address != wallet.address || after.value != target)
        throw L"写入后未能读回预期余额，请刷新。";
    log << tr(L"金币 ") << wallet.value << L" → " << after.value << L'\n';
    return {wallet.value, after.value, oracle};
}


