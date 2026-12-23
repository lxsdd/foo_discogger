#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <windows.h>
#include <wincrypt.h>
#pragma comment(lib, "crypt32.lib")

namespace discogger_auth {
inline constexpr char marker[] = "discogger:personal:dpapi:v1";
inline bool valid(std::string_view token) {
    return token.size() >= 16 && token.size() <= 256 &&
        token.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == token.npos;
}
struct output_blob {
    DATA_BLOB data{};
    ~output_blob() {
        if (data.pbData) {
            SecureZeroMemory(data.pbData, data.cbData);
            LocalFree(data.pbData);
        }
    }
};
inline std::string protect(std::string_view token) {
    if (!valid(token)) return {};
    DATA_BLOB input{static_cast<DWORD>(token.size()), reinterpret_cast<BYTE*>(const_cast<char*>(token.data()))};
    output_blob out;
    if (!CryptProtectData(&input, L"Discogger", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out.data)) return {};
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    DWORD size = 0;
    if (!CryptBinaryToStringA(out.data.pbData, out.data.cbData, flags, nullptr, &size) || !size) return {};
    std::string encoded(size, '\0');
    if (!CryptBinaryToStringA(out.data.pbData, out.data.cbData, flags, encoded.data(), &size)) return {};
    encoded.resize(size);
    return encoded;
}
inline std::string recover(std::string_view encoded) {
    if (encoded.empty() || encoded.size() > 4096) return {};
    DWORD size = static_cast<DWORD>(encoded.size());
    std::vector<BYTE> bytes(size);
    if (!CryptStringToBinaryA(encoded.data(), size, CRYPT_STRING_BASE64, bytes.data(), &size, nullptr, nullptr)) return {};
    DATA_BLOB input{size, bytes.data()};
    output_blob out;
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out.data)) return {};
    const std::string_view token(reinterpret_cast<const char*>(out.data.pbData), out.data.cbData);
    return valid(token) ? std::string(token) : std::string();
}
inline std::string header(std::string_view encoded) {
    const auto token = recover(encoded);
    return token.empty() ? std::string() : "Authorization: Discogs token=" + token;
}
}
