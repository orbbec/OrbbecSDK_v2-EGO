#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace OmniBle { namespace Diagnostics {

inline std::string Hex(const uint8_t* bytes, size_t size) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string text;
    for (size_t i = 0; i < size; ++i) {
        if (i != 0) text += ' ';
        text += digits[bytes[i] >> 4];
        text += digits[bytes[i] & 15];
    }
    return text;
}

inline std::string Quote(const std::string& value) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string text = "\"";
    for (unsigned char c : value) {
        if (c == '\\' || c == '"') {
            text += '\\';
            text += static_cast<char>(c);
        } else if (c < 32 || c == 127) {
            text += "\\x";
            text += digits[c >> 4];
            text += digits[c & 15];
        } else {
            text += static_cast<char>(c);
        }
    }
    return text + '"';
}

// A deterministic digest of the bytes passed to GATT, including field padding.
// This is for comparing requests; plaintext password bytes are never logged.
inline std::string Sha256(const uint8_t* data, size_t size) {
    constexpr uint32_t constants[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::array<uint32_t, 8> hash = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::vector<uint8_t> padded;
    if (size != 0) padded.assign(data, data + size);
    padded.push_back(0x80);
    while (padded.size() % 64 != 56) padded.push_back(0);
    const uint64_t bits = static_cast<uint64_t>(size) * 8;
    for (int shift = 56; shift >= 0; shift -= 8) padded.push_back(static_cast<uint8_t>(bits >> shift));
    auto rotate = [](uint32_t value, unsigned shift) { return (value >> shift) | (value << (32 - shift)); };
    for (size_t offset = 0; offset < padded.size(); offset += 64) {
        uint32_t words[64]{};
        for (size_t i = 0; i < 16; ++i) {
            const uint8_t* p = padded.data() + offset + i * 4;
            words[i] = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
        }
        for (size_t i = 16; i < 64; ++i) {
            const uint32_t s0 = rotate(words[i - 15], 7) ^ rotate(words[i - 15], 18) ^ (words[i - 15] >> 3);
            const uint32_t s1 = rotate(words[i - 2], 17) ^ rotate(words[i - 2], 19) ^ (words[i - 2] >> 10);
            words[i] = words[i - 16] + s0 + words[i - 7] + s1;
        }
        auto work = hash;
        for (size_t i = 0; i < 64; ++i) {
            const uint32_t sum1 = rotate(work[4], 6) ^ rotate(work[4], 11) ^ rotate(work[4], 25);
            const uint32_t choice = (work[4] & work[5]) ^ (~work[4] & work[6]);
            const uint32_t t1 = work[7] + sum1 + choice + constants[i] + words[i];
            const uint32_t sum0 = rotate(work[0], 2) ^ rotate(work[0], 13) ^ rotate(work[0], 22);
            const uint32_t majority = (work[0] & work[1]) ^ (work[0] & work[2]) ^ (work[1] & work[2]);
            const uint32_t t2 = sum0 + majority;
            for (size_t j = 7; j > 0; --j) work[j] = work[j - 1];
            work[4] += t1;
            work[0] = t1 + t2;
        }
        for (size_t i = 0; i < hash.size(); ++i) hash[i] += work[i];
    }
    constexpr char digits[] = "0123456789abcdef";
    std::string digest;
    for (uint32_t word : hash) {
        for (int shift = 28; shift >= 0; shift -= 4) digest += digits[(word >> shift) & 15];
    }
    return digest;
}

inline std::string DescribeWifiRequest(const uint8_t* data, size_t size) {
    std::string text = "bytes=" + std::to_string(size);
    if (data == nullptr || size != 68 || std::memcmp(data, "A001", 4) != 0) {
        return text + " credential_fields=redacted format=unexpected";
    }
    size_t ssid_size = 0;
    size_t password_size = 0;
    while (ssid_size < 32 && data[4 + ssid_size] != 0) ++ssid_size;
    while (password_size < 32 && data[36 + password_size] != 0) ++password_size;
    return text + " ssid=" + Quote(std::string(reinterpret_cast<const char*>(data + 4), ssid_size)) +
           " ssid_bytes=" + std::to_string(ssid_size) + " password_bytes=" + std::to_string(password_size) +
           " ssid_field_hex=" + Hex(data + 4, 32) + " password_field_sha256=" + Sha256(data + 36, 32) +
           " request_sha256=" + Sha256(data, size) + " password=redacted";
}

} }  // namespace OmniBle::Diagnostics
