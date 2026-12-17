#include "newui/markdown.h"

#include "newui/utils.h"

#include <cwctype>

namespace newui {

    namespace {

        using Rendered = Markdown::Rendered;

        bool isSpace(wchar_t c) { return c == L' ' || c == L'\t'; }
        bool isWordChar(wchar_t c) { return std::iswalnum(c) != 0 || c == L'_'; }
        bool isAsciiPunctuation(wchar_t c) { return c < 128 && std::iswpunct(c) != 0; }

        std::size_t leadingSpaces(std::wstring_view line) {
            std::size_t n = 0;
            while (n < line.size() && isSpace(line[n])) {
                ++n;
            }
            return n;
        }

        std::wstring_view trimmed(std::wstring_view s) {
            std::size_t first = 0;
            while (first < s.size() && isSpace(s[first])) {
                ++first;
            }
            std::size_t last = s.size();
            while (last > first && isSpace(s[last - 1])) {
                --last;
            }
            return s.substr(first, last - first);
        }

        void addRange(Rendered& out, std::size_t start, std::size_t end, const char* style) {
            if (end > start) {
                out.ranges.push_back(text::TextStyleRange{start, end - start, style, {}});
            }
        }

        // http:// or https:// starting at i, at a word start: its length, trailing punctuation left out; 0 if none.
        std::size_t bareUrlLength(std::wstring_view s, std::size_t i) {
            if (i > 0 && isWordChar(s[i - 1])) {
                return 0;
            }
            const std::wstring_view rest = s.substr(i);
            if (rest.rfind(L"http://", 0) != 0 && rest.rfind(L"https://", 0) != 0) {
                return 0;
            }
            std::size_t end = rest.find(L"://") + 3;
            while (end < rest.size() && !isSpace(rest[end]) && rest[end] != L'<' && rest[end] != L'>') {
                ++end;
            }
            while (end > 0 && (rest[end - 1] == L'.' || rest[end - 1] == L',' || rest[end - 1] == L';' ||
                               rest[end - 1] == L':' || rest[end - 1] == L'!' || rest[end - 1] == L'?' ||
                               rest[end - 1] == L')' || rest[end - 1] == L'\'' || rest[end - 1] == L'"')) {
                --end;
            }
            return rest.substr(0, end).find(L"://") + 3 < end ? end : 0;
        }

        // The closing `delimiter` for an emphasis opened at `open` (just past the opener), or npos. Closers are not
        // preceded by a space; an underscore closer is not followed by a word character.
        std::size_t findCloser(std::wstring_view s, std::size_t open, std::wstring_view delimiter) {
            for (std::size_t j = open + 1; j + delimiter.size() <= s.size(); ++j) {
                if (s[j] == L'\\') {
                    ++j;
                    continue;
                }
                if (s[j] == L'`') {
                    const std::size_t close = s.find(L'`', j + 1);
                    if (close == std::wstring_view::npos) {
                        return std::wstring_view::npos;
                    }
                    j = close;
                    continue;
                }
                if (s.substr(j, delimiter.size()) != delimiter || isSpace(s[j - 1])) {
                    continue;
                }
                const std::size_t after = j + delimiter.size();
                if (delimiter[0] == L'_' && after < s.size() && isWordChar(s[after])) {
                    continue;
                }
                // A single "*" or "_" does not close against part of a longer run ("**").
                if (delimiter.size() == 1 && ((after < s.size() && s[after] == delimiter[0]) || s[j - 1] == delimiter[0])) {
                    continue;
                }
                return j;
            }
            return std::wstring_view::npos;
        }

        void appendInline(std::wstring_view s, Rendered& out) {
            for (std::size_t i = 0; i < s.size();) {
                const wchar_t c = s[i];
                if (c == L'\\' && i + 1 < s.size() && isAsciiPunctuation(s[i + 1])) {
                    out.text += s[i + 1];
                    i += 2;
                    continue;
                }
                if (c == L'`') {
                    std::size_t run = 0;
                    while (i + run < s.size() && s[i + run] == L'`') {
                        ++run;
                    }
                    const std::wstring ticks(run, L'`');
                    std::size_t close = s.find(ticks, i + run);
                    while (close != std::wstring_view::npos && close + run < s.size() && s[close + run] == L'`') {
                        close = s.find(ticks, close + run + 1);
                    }
                    if (close == std::wstring_view::npos) {
                        out.text.append(ticks);
                        i += run;
                        continue;
                    }
                    std::wstring_view code = s.substr(i + run, close - i - run);
                    if (code.size() >= 2 && code.front() == L' ' && code.back() == L' ' && trimmed(code).size() > 0) {
                        code = code.substr(1, code.size() - 2);
                    }
                    const std::size_t start = out.text.size();
                    out.text.append(code);
                    addRange(out, start, out.text.size(), Markdown::kCodeStyle);
                    i = close + run;
                    continue;
                }
                if (c == L'*' || c == L'_') {
                    const bool canOpen = i + 1 < s.size() && !isSpace(s[i + 1]) &&
                                         (c == L'*' || i == 0 || !isWordChar(s[i - 1]));
                    if (canOpen) {
                        const bool doubled = i + 2 < s.size() && s[i + 1] == c && !isSpace(s[i + 2]);
                        const std::wstring delimiter(doubled ? 2 : 1, c);
                        const std::size_t close = findCloser(s, i + delimiter.size(), delimiter);
                        if (close != std::wstring_view::npos) {
                            const std::size_t start = out.text.size();
                            appendInline(s.substr(i + delimiter.size(), close - i - delimiter.size()), out);
                            addRange(out, start, out.text.size(), doubled ? Markdown::kBoldStyle : Markdown::kItalicStyle);
                            i = close + delimiter.size();
                            continue;
                        }
                    }
                    out.text += c;
                    ++i;
                    continue;
                }
                if (c == L'[') {
                    const std::size_t closeText = s.find(L"](", i + 1);
                    const std::size_t closeUrl = closeText == std::wstring_view::npos ? closeText : s.find(L')', closeText + 2);
                    if (closeUrl != std::wstring_view::npos && s.substr(i + 1, closeText - i - 1).find(L'[') == std::wstring_view::npos) {
                        const std::size_t start = out.text.size();
                        appendInline(s.substr(i + 1, closeText - i - 1), out);
                        const std::wstring_view target = trimmed(s.substr(closeText + 2, closeUrl - closeText - 2));
                        addRange(out, start, out.text.size(), Markdown::kLinkStyle);
                        out.links.push_back(Markdown::Link{start, out.text.size() - start, wideToUtf8(std::wstring(target))});
                        i = closeUrl + 1;
                        continue;
                    }
                }
                if (c == L'<') {
                    const std::size_t close = s.find(L'>', i + 1);
                    if (close != std::wstring_view::npos && bareUrlLength(s.substr(i + 1, close - i - 1), 0) == close - i - 1) {
                        const std::wstring_view url = s.substr(i + 1, close - i - 1);
                        const std::size_t start = out.text.size();
                        out.text.append(url);
                        addRange(out, start, out.text.size(), Markdown::kLinkStyle);
                        out.links.push_back(Markdown::Link{start, url.size(), wideToUtf8(std::wstring(url))});
                        i = close + 1;
                        continue;
                    }
                }
                if (c == L'h') {
                    const std::size_t length = bareUrlLength(s, i);
                    if (length > 0) {
                        const std::wstring_view url = s.substr(i, length);
                        const std::size_t start = out.text.size();
                        out.text.append(url);
                        addRange(out, start, out.text.size(), Markdown::kLinkStyle);
                        out.links.push_back(Markdown::Link{start, length, wideToUtf8(std::wstring(url))});
                        i += length;
                        continue;
                    }
                }
                out.text += c;
                ++i;
            }
        }

        // "---", "***", "___", "- - -": three or more of one of -*_ and nothing else but spaces.
        bool isRule(std::wstring_view line) {
            const std::wstring_view t = trimmed(line);
            if (t.empty() || leadingSpaces(line) > 3 || (t[0] != L'-' && t[0] != L'*' && t[0] != L'_')) {
                return false;
            }
            std::size_t count = 0;
            for (wchar_t c : t) {
                if (c == t[0]) {
                    ++count;
                } else if (!isSpace(c)) {
                    return false;
                }
            }
            return count >= 3;
        }

        // The fence a line opens or closes ("```" or "~~~", three or more), or empty.
        std::wstring_view fenceOf(std::wstring_view line) {
            const std::size_t indent = leadingSpaces(line);
            if (indent > 3 || indent >= line.size() || (line[indent] != L'`' && line[indent] != L'~')) {
                return {};
            }
            std::size_t n = 0;
            while (indent + n < line.size() && line[indent + n] == line[indent]) {
                ++n;
            }
            return n >= 3 ? line.substr(indent, n) : std::wstring_view();
        }

        std::string fenceLanguage(std::wstring_view info) {
            const std::wstring_view t = trimmed(info);
            std::string language;
            for (wchar_t c : t) {
                if (isSpace(c) || c == L'{' || c == L',') {
                    break;
                }
                language += static_cast<char>(c < 128 ? std::towlower(c) : L'?');
            }
            return language;
        }

    }

    Markdown::Rendered Markdown::render(std::wstring_view source) {
        Rendered out;
        std::vector<std::wstring_view> lines;
        for (std::size_t start = 0; start <= source.size();) {
            std::size_t end = source.find(L'\n', start);
            if (end == std::wstring_view::npos) {
                end = source.size();
            }
            std::wstring_view line = source.substr(start, end - start);
            if (!line.empty() && line.back() == L'\r') {
                line.remove_suffix(1);
            }
            lines.push_back(line);
            start = end + 1;
        }
        const bool endsWithNewline = !source.empty() && source.back() == L'\n';
        if (endsWithNewline) {
            lines.pop_back();   // the empty "line" after the last newline
        }

        std::wstring_view fence;        // open fence, empty when not in a code block
        CodeBlock block;
        bool lastBlank = true;           // collapses blank lines, and drops leading ones
        for (std::size_t n = 0; n < lines.size(); ++n) {
            const std::wstring_view line = lines[n];
            if (!fence.empty()) {
                const std::wstring_view closer = fenceOf(line);
                if (closer.size() >= fence.size() && closer[0] == fence[0] && trimmed(line).size() == closer.size()) {
                    block.length = out.text.size() > block.start ? out.text.size() - 1 - block.start : 0;
                    block.closed = true;
                    out.codeBlocks.push_back(block);
                    fence = {};
                    lastBlank = false;
                    continue;
                }
                const std::size_t start = out.text.size();
                out.text.append(line);
                out.text += L'\n';
                addRange(out, start, out.text.size(), kCodeBlockStyle);
                continue;
            }
            const std::wstring_view opener = fenceOf(line);
            if (!opener.empty() && (opener[0] == L'~' || line.find(L'`', leadingSpaces(line) + opener.size()) == std::wstring_view::npos)) {
                fence = opener;
                block = CodeBlock{};
                block.start = out.text.size();
                block.language = fenceLanguage(line.substr(leadingSpaces(line) + opener.size()));
                continue;
            }
            if (trimmed(line).empty()) {
                if (!lastBlank) {
                    out.text += L'\n';
                }
                lastBlank = true;
                continue;
            }
            lastBlank = false;

            const std::size_t lineStart = out.text.size();
            const std::size_t indent = leadingSpaces(line);
            const std::wstring_view body = line.substr(indent);
            std::size_t hashes = 0;
            while (hashes < body.size() && body[hashes] == L'#') {
                ++hashes;
            }
            if (indent <= 3 && hashes >= 1 && hashes <= 6 && (hashes == body.size() || isSpace(body[hashes]))) {
                std::wstring_view title = trimmed(body.substr(hashes));
                while (!title.empty() && title.back() == L'#') {
                    title.remove_suffix(1);
                }
                appendInline(trimmed(title), out);
                addRange(out, lineStart, out.text.size(), kHeadingStyle);
            } else if (isRule(line)) {
                out.text.append(kRuleLength, kRule);
                addRange(out, lineStart, out.text.size(), kMarkerStyle);
            } else if (indent <= 3 && !body.empty() && body[0] == L'>') {
                std::wstring_view quoted = body.substr(1);
                if (!quoted.empty() && isSpace(quoted[0])) {
                    quoted.remove_prefix(1);
                }
                out.text += L"  ";
                appendInline(quoted, out);
                addRange(out, lineStart, out.text.size(), kQuoteStyle);
            } else {
                const std::size_t level = indent / kIndentPerLevel;
                std::size_t digits = 0;
                while (digits < body.size() && digits < 9 && body[digits] >= L'0' && body[digits] <= L'9') {
                    ++digits;
                }
                const bool bullet = body.size() >= 2 && (body[0] == L'-' || body[0] == L'*' || body[0] == L'+') && isSpace(body[1]);
                const bool numbered = digits > 0 && digits + 1 < body.size() && (body[digits] == L'.' || body[digits] == L')') &&
                                      isSpace(body[digits + 1]);
                if (bullet || numbered) {
                    out.text.append(level * kIndentPerLevel, L' ');
                    const std::size_t markerStart = out.text.size();
                    if (bullet) {
                        out.text += kBullet;
                    } else {
                        out.text.append(body.substr(0, digits + 1));
                    }
                    addRange(out, markerStart, out.text.size(), kMarkerStyle);
                    out.text += L' ';
                    appendInline(trimmed(body.substr(bullet ? 2 : digits + 2)), out);
                } else {
                    appendInline(line.substr(indent <= 3 ? indent : 0), out);
                }
            }
            out.text += L'\n';
        }
        if (!fence.empty()) {
            block.length = out.text.size() > block.start ? out.text.size() - 1 - block.start : 0;
            block.closed = false;
            out.codeBlocks.push_back(block);
        }
        if (!endsWithNewline && !out.text.empty() && out.text.back() == L'\n') {
            out.text.pop_back();
            // A range that ran over the dropped newline (a code line) ends with the text.
            for (text::TextStyleRange& range : out.ranges) {
                if (range.start + range.length > out.text.size()) {
                    range.length = out.text.size() - range.start;
                }
            }
        }
        return out;
    }

}
