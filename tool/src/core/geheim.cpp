#include "core/geheim.h"

#include <windows.h>
#include <wincrypt.h>

#include <vector>

namespace core {
namespace {

int Ziffer(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

}  // namespace

std::string GeheimVerschluesseln(const std::string& klar) {
    if (klar.empty()) return {};
    DATA_BLOB ein = {(DWORD)klar.size(), (BYTE*)klar.data()};
    DATA_BLOB aus = {};
    if (!::CryptProtectData(&ein, L"RAW-TURN", nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &aus))
        return {};
    static const char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(aus.cbData * 2);
    for (DWORD i = 0; i < aus.cbData; ++i) {
        hex += kHex[aus.pbData[i] >> 4];
        hex += kHex[aus.pbData[i] & 15];
    }
    ::LocalFree(aus.pbData);
    return hex;
}

std::string GeheimEntschluesseln(const std::string& hex) {
    if (hex.empty() || hex.size() % 2 != 0) return {};
    std::vector<BYTE> roh;
    roh.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        const int h = Ziffer(hex[i]), l = Ziffer(hex[i + 1]);
        if (h < 0 || l < 0) return {};
        roh.push_back((BYTE)(h * 16 + l));
    }
    DATA_BLOB ein = {(DWORD)roh.size(), roh.data()};
    DATA_BLOB aus = {};
    if (!::CryptUnprotectData(&ein, nullptr, nullptr, nullptr, nullptr,
                              CRYPTPROTECT_UI_FORBIDDEN, &aus))
        return {};
    std::string klar((const char*)aus.pbData, aus.cbData);
    ::SecureZeroMemory(aus.pbData, aus.cbData);
    ::LocalFree(aus.pbData);
    return klar;
}

}  // namespace core
