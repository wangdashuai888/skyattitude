#pragma once
#include <stddef.h>
#include <stdint.h>

namespace firmware_upload {
// ESP image header is 24 bytes, first segment header 8 bytes, app descriptor
// starts at byte 32. A bootloader/merged flash image has no app descriptor here.
inline bool applicationPrefix(const uint8_t *p, size_t count) {
    return count >= 36 && p[0] == 0xe9 && p[1] > 0 && p[1] <= 16 &&
           p[12] == 9 && p[13] == 0 && // ESP_CHIP_ID_ESP32S3
           p[32] == 0x32 && p[33] == 0x54 && p[34] == 0xcd && p[35] == 0xab;
}
inline bool parseSize(const char *text, size_t maximum, size_t &out) {
    if (!text || !*text) return false;
    size_t size = 0;
    for (const char *p = text; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
        const size_t digit = *p - '0';
        if (digit > maximum || size > (maximum - digit) / 10) return false;
        size = size * 10 + digit;
    }
    if (size < 288 || size > maximum) return false;
    out = size;
    return true;
}
}
