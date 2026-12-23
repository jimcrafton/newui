#pragma once

#include "textstyle.h"

#include <string>
#include <string_view>
#include <vector>

namespace newui {

    // Markdown to styled text for a TextControl: the plain text to show, with the markers taken out, and ranges naming
    // the k*Style styles (the caller's TextStyleSheet says how each looks). A small subset, chosen for chat replies:
    // paragraphs (line breaks kept), ATX headings, - * + and numbered lists, > quotes, --- rules, fenced code blocks
    // (an unclosed fence runs to the end, as while a reply streams), `code`, **bold**, *italic*, [text](url),
    // <url> and bare http(s) links, and backslash escapes. Anything else is shown as written.
    // @reflect ignore=true
    class Markdown {
    public:
        static constexpr const char* kBoldStyle = "md-bold";
        static constexpr const char* kItalicStyle = "md-italic";
        static constexpr const char* kCodeStyle = "md-code";              // inline `code`
        static constexpr const char* kCodeBlockStyle = "md-codeblock";    // every line of a fenced block
        static constexpr const char* kHeadingStyle = "md-heading";
        static constexpr const char* kLinkStyle = "md-link";
        static constexpr const char* kQuoteStyle = "md-quote";
        static constexpr const char* kMarkerStyle = "md-marker";          // list bullets and numbers, the rule line

        static constexpr char16_t kBullet = 0x2022;
        static constexpr char16_t kRule = 0x2500;
        static constexpr std::size_t kRuleLength = 24;
        static constexpr std::size_t kIndentPerLevel = 2;   // spaces per list nesting level

        struct CodeBlock {
            std::size_t start = 0;    // in Rendered::text
            std::size_t length = 0;   // the code, without the fences; ends before the last line's newline
            std::string language;     // the fence's info string, first word, lower case; may be empty
            bool closed = false;      // false: the fence was still open at the end of the source
        };

        struct Link {
            std::size_t start = 0;
            std::size_t length = 0;
            std::string target;       // UTF-8, as written
        };

        struct Rendered {
            std::u16string text;
            std::vector<text::TextStyleRange> ranges;
            std::vector<CodeBlock> codeBlocks;
            std::vector<Link> links;
        };

        static Rendered render(std::u16string_view source);
    };

}
