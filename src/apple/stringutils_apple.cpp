#include "newui/utils.h"

#include <CoreFoundation/CoreFoundation.h>

// The Apple half of the string helpers that Windows implements with its own APIs (src/utils.cpp).

namespace newui {

std::string toLowerCase(const std::string& text)
{
    if (text.empty()) return std::string();
    CFStringRef source = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(text.data()), static_cast<CFIndex>(text.size()),
                                                 kCFStringEncodingUTF8, false);
    if (source == nullptr) return text;   // not valid UTF-8: leave it
    CFMutableStringRef lowered = CFStringCreateMutableCopy(nullptr, 0, source);
    CFRelease(source);
    if (lowered == nullptr) return text;
    CFStringLowercase(lowered, nullptr);   // full Unicode, locale-independent
    std::string result(static_cast<std::size_t>(CFStringGetMaximumSizeForEncoding(CFStringGetLength(lowered), kCFStringEncodingUTF8)) + 1, '\0');
    const bool ok = CFStringGetCString(lowered, result.data(), static_cast<CFIndex>(result.size()), kCFStringEncodingUTF8);
    CFRelease(lowered);
    if (!ok) return text;
    result.resize(std::char_traits<char>::length(result.c_str()));
    return result;
}

}
