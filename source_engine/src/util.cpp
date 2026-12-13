#include "util.h"
#include <3ds.h>
#include <cstdio>
#include <cstring>
#include <deque>
#include <sys/stat.h>

namespace zato {

namespace {
std::deque<std::string> g_log;
constexpr size_t kLogTail = 256;
bool g_log_ready = false;
} // namespace

void logInit() {
    if (g_log_ready) return;
    g_log_ready = true;
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/zato-3ds", 0777);
    FILE* f = fopen("sdmc:/3ds/zato-3ds/audit_log.txt", "w");
    if (f) {
        fprintf(f, "=== Z.A.T.O. 3DS native port log ===\n");
        fclose(f);
    }
}

void logLine(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    g_log.push_back(buf);
    while (g_log.size() > kLogTail) g_log.pop_front();

    svcOutputDebugString(buf, strlen(buf));

    FILE* f = fopen("sdmc:/3ds/zato-3ds/audit_log.txt", "a");
    if (f) {
        fprintf(f, "%s\n", buf);
        fclose(f);
    }
}

const std::vector<std::string>& logTail() {
    static std::vector<std::string> snapshot;
    snapshot.assign(g_log.begin(), g_log.end());
    return snapshot;
}

size_t utf8CharCount(const std::string& s) {
    size_t count = 0;
    bool tag = false;
    for (unsigned char c : s) {
        if (c == '{') tag = true;
        if (!tag && (c & 0xc0) != 0x80) ++count;
        if (c == '}') tag = false;
    }
    return count;
}

std::string utf8Prefix(const std::string& s, size_t max_chars) {
    if (max_chars == 0 || s.empty()) return std::string();
    size_t n = 0, i = 0;
    while (i < s.size()) {
        if (s[i] == '{') {
            size_t end = s.find('}', i);
            if (end == std::string::npos) break;
            i = end + 1;
            continue;
        }
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if      ((c & 0xF8) == 0xF0) len = 4;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xE0) == 0xC0) len = 2;
        if (i + len > s.size()) break; // truncated tail byte sequence
        if (n == max_chars) break;
        ++n;
        i += len;
    }
    return s.substr(0, i);
}

void utf8Decode(const std::string& s, std::vector<uint32_t>& out) {
    out.clear();
    out.reserve(s.size());
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        size_t len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n) {
            cp = (c & 0x1F) << 6 | (static_cast<unsigned char>(s[i + 1]) & 0x3F);
            len = 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < n) {
            cp = (c & 0x0F) << 12 |
                 (static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6 |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3F);
            len = 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n) {
            cp = (c & 0x07) << 18 |
                 (static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12 |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6 |
                 (static_cast<unsigned char>(s[i + 3]) & 0x3F);
            len = 4;
        } else {
            cp = 0xFFFD;
        }
        out.push_back(cp);
        i += len;
    }
}

void utf8Append(std::string& s, uint32_t cp) {
    if (cp < 0x80) {
        s.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        s.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        s.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        s.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        s.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string utf8Truncate(const std::string& s, size_t max_bytes) {
    if (s.size() <= max_bytes) return s;
    size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
    return s.substr(0, cut);
}

} // namespace zato
