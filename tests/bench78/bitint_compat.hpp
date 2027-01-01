// Sustituto de `unsigned _BitInt(N)` (C++26 / MSVC) para GCC 12: entero sin signo de N bits con las operaciones que usa gdart.
#pragma once
#include <cstdint>
#include <cstring>
#include <concepts>
template <int N>
struct BitIntN {
    static constexpr int kWords = (N + 63) / 64;
    uint64_t w[kWords] = {};
    BitIntN() = default;
    template <std::integral T>
    BitIntN(T v) { w[0] = uint64_t(v); }
    static BitIntN from(uint64_t v) { BitIntN b; b.w[0] = v; return b; }
    BitIntN& operator|=(const BitIntN& o) { for (int i = 0; i < kWords; ++i) w[i] |= o.w[i]; return *this; }
    BitIntN& operator&=(const BitIntN& o) { for (int i = 0; i < kWords; ++i) w[i] &= o.w[i]; return *this; }
    BitIntN& operator^=(const BitIntN& o) { for (int i = 0; i < kWords; ++i) w[i] ^= o.w[i]; return *this; }
    friend BitIntN operator|(BitIntN a, const BitIntN& b) { return a |= b; }
    friend BitIntN operator&(BitIntN a, const BitIntN& b) { return a &= b; }
    friend BitIntN operator^(BitIntN a, const BitIntN& b) { return a ^= b; }
    BitIntN operator~() const { BitIntN r; for (int i = 0; i < kWords; ++i) r.w[i] = ~w[i]; return r; }
    BitIntN& operator<<=(int s) {
        if (s <= 0) return *this;
        if (s >= N) { for (auto& v : w) v = 0; return *this; }
        int ws = s / 64, bs = s % 64;
        for (int i = kWords - 1; i >= 0; --i) {
            uint64_t v = i - ws >= 0 ? w[i - ws] : 0;
            if (bs) { v <<= bs; if (i - ws - 1 >= 0) v |= w[i - ws - 1] >> (64 - bs); }
            w[i] = v;
        }
        return *this;
    }
    BitIntN& operator>>=(int s) {
        if (s <= 0) return *this;
        if (s >= N) { for (auto& v : w) v = 0; return *this; }
        int ws = s / 64, bs = s % 64;
        for (int i = 0; i < kWords; ++i) {
            uint64_t v = i + ws < kWords ? w[i + ws] : 0;
            if (bs) { v >>= bs; if (i + ws + 1 < kWords) v |= w[i + ws + 1] << (64 - bs); }
            w[i] = v;
        }
        return *this;
    }
    friend BitIntN operator<<(BitIntN a, int s) { return a <<= s; }
    friend BitIntN operator>>(BitIntN a, int s) { return a >>= s; }
    friend bool operator==(const BitIntN& a, const BitIntN& b) { for (int i = 0; i < kWords; ++i) if (a.w[i] != b.w[i]) return false; return true; }
    friend bool operator!=(const BitIntN& a, const BitIntN& b) { return !(a == b); }
    friend bool operator<(const BitIntN& a, const BitIntN& b) { for (int i = kWords - 1; i >= 0; --i) if (a.w[i] != b.w[i]) return a.w[i] < b.w[i]; return false; }
    explicit operator bool() const { for (int i = 0; i < kWords; ++i) if (w[i]) return true; return false; }
    BitIntN& operator-=(const BitIntN& o) {
        uint64_t borrow = 0;
        for (int i = 0; i < kWords; ++i) {
            uint64_t a = w[i], b = o.w[i];
            uint64_t t1 = a - b, t2 = t1 - borrow;
            borrow = (a < b) || (t1 < borrow);
            w[i] = t2;
        }
        return *this;
    }
    friend BitIntN operator-(BitIntN a, const BitIntN& b) { return a -= b; }
    explicit operator uint64_t() const { return w[0]; }
};
