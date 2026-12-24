
#ifndef MISC_H
#define MISC_H

#include <vector>
#include <string>

#include <messier/integers.hpp>

#define SIZE_MB 1000000

std::vector<std::string> tokenize(const std::string& str, char delim);
u64 time_ms();

inline u64 mul_hi64(u64 h, u64 c)
{
    return (u128(h) * u128(c)) >> 64;
}

#endif // MISC_H
