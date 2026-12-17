// Markdown::render: chat-reply markdown to plain text plus named style ranges.

#include "newui/markdown.h"

#include <gtest/gtest.h>

#include <string>

namespace {

class MarkdownRender : public ::testing::Test {
protected:
    using Md = newui::Markdown;

    // The text under each range of `style`, in order.
    static std::vector<std::wstring> styled(const Md::Rendered& r, const char* style) {
        std::vector<std::wstring> out;
        for (const newui::text::TextStyleRange& range : r.ranges) {
            if (range.style == style) {
                out.push_back(r.text.substr(range.start, range.length));
            }
        }
        return out;
    }
};

} // namespace

TEST_F(MarkdownRender, PlainTextIsUnchanged) {
    EXPECT_EQ(Md::render(L"Hello there.\nSecond line.").text, L"Hello there.\nSecond line.");
    EXPECT_EQ(Md::render(L"ends with a newline\n").text, L"ends with a newline\n");
    EXPECT_TRUE(Md::render(L"plain").ranges.empty());
    EXPECT_EQ(Md::render(L"").text, L"");
}

TEST_F(MarkdownRender, BlankLinesCollapseAndLeadingOnesGo) {
    EXPECT_EQ(Md::render(L"\n\nA\n\n\n\nB").text, L"A\n\nB");
}

TEST_F(MarkdownRender, InlineCodeBoldItalic) {
    const Md::Rendered r = Md::render(L"Use `std::move` with **care** and *thought*, or __this__ and _that_.");
    EXPECT_EQ(r.text, L"Use std::move with care and thought, or this and that.");
    EXPECT_EQ(styled(r, Md::kCodeStyle), (std::vector<std::wstring>{L"std::move"}));
    EXPECT_EQ(styled(r, Md::kBoldStyle), (std::vector<std::wstring>{L"care", L"this"}));
    EXPECT_EQ(styled(r, Md::kItalicStyle), (std::vector<std::wstring>{L"thought", L"that"}));
}

TEST_F(MarkdownRender, MarkersThatDoNotCloseStayAsWritten) {
    EXPECT_EQ(Md::render(L"a * b * c").text, L"a * b * c");
    EXPECT_EQ(Md::render(L"2*3 and **unclosed").text, L"2*3 and **unclosed");
    EXPECT_EQ(Md::render(L"snake_case_name and file_name.cpp").text, L"snake_case_name and file_name.cpp");
    EXPECT_EQ(Md::render(L"a `tick").text, L"a `tick");
    EXPECT_TRUE(Md::render(L"snake_case_name").ranges.empty());
}

TEST_F(MarkdownRender, CodeSpansKeepTheirInsidesLiteral) {
    const Md::Rendered r = Md::render(L"``a `b` c`` and `**not bold**`");
    EXPECT_EQ(r.text, L"a `b` c and **not bold**");
    EXPECT_TRUE(styled(r, Md::kBoldStyle).empty());
    EXPECT_EQ(styled(r, Md::kCodeStyle).size(), 2u);
}

TEST_F(MarkdownRender, EscapesShowTheCharacter) {
    EXPECT_EQ(Md::render(L"\\*not italic\\* and C:\\path").text, L"*not italic* and C:\\path");
}

TEST_F(MarkdownRender, BoldCanHoldItalic) {
    const Md::Rendered r = Md::render(L"**very *much* so**");
    EXPECT_EQ(r.text, L"very much so");
    EXPECT_EQ(styled(r, Md::kBoldStyle), (std::vector<std::wstring>{L"very much so"}));
    EXPECT_EQ(styled(r, Md::kItalicStyle), (std::vector<std::wstring>{L"much"}));
}

TEST_F(MarkdownRender, Links) {
    const Md::Rendered r = Md::render(L"See [the docs](https://example.com/a) or <https://x.org> or https://y.org/p.");
    EXPECT_EQ(r.text, L"See the docs or https://x.org or https://y.org/p.");
    ASSERT_EQ(r.links.size(), 3u);
    EXPECT_EQ(r.links[0].target, "https://example.com/a");
    EXPECT_EQ(r.text.substr(r.links[0].start, r.links[0].length), L"the docs");
    EXPECT_EQ(r.links[1].target, "https://x.org");
    EXPECT_EQ(r.links[2].target, "https://y.org/p");   // the full stop is not part of it
    EXPECT_EQ(styled(r, Md::kLinkStyle).size(), 3u);
}

TEST_F(MarkdownRender, HeadingsRulesAndQuotes) {
    const Md::Rendered r = Md::render(L"## Plan ##\ntext\n---\n> quoted *bit*");
    const std::wstring rule(Md::kRuleLength, Md::kRule);
    EXPECT_EQ(r.text, L"Plan\ntext\n" + rule + L"\n  quoted bit");
    EXPECT_EQ(styled(r, Md::kHeadingStyle), (std::vector<std::wstring>{L"Plan"}));
    EXPECT_EQ(styled(r, Md::kQuoteStyle), (std::vector<std::wstring>{L"  quoted bit"}));
    EXPECT_EQ(styled(r, Md::kItalicStyle), (std::vector<std::wstring>{L"bit"}));
    EXPECT_EQ(Md::render(L"#hashtag").text, L"#hashtag");   // no space: not a heading
}

TEST_F(MarkdownRender, ListsGetBulletsNumbersAndNesting) {
    const Md::Rendered r = Md::render(L"- one\n  * nested `x`\n1. first\n10) tenth");
    const std::wstring bullet(1, Md::kBullet);
    EXPECT_EQ(r.text, bullet + L" one\n  " + bullet + L" nested x\n1. first\n10) tenth");
    EXPECT_EQ(styled(r, Md::kMarkerStyle), (std::vector<std::wstring>{bullet, bullet, L"1.", L"10)"}));
    EXPECT_EQ(Md::render(L"-not a list").text, L"-not a list");
}

TEST_F(MarkdownRender, FencedCodeIsVerbatimAndRecorded) {
    const Md::Rendered r = Md::render(L"Before:\n```C++ title\nint *p = **q; // `x`\n\n  indented\n```\nAfter **b**");
    EXPECT_EQ(r.text, L"Before:\nint *p = **q; // `x`\n\n  indented\nAfter b");
    ASSERT_EQ(r.codeBlocks.size(), 1u);
    const Md::CodeBlock& block = r.codeBlocks[0];
    EXPECT_EQ(block.language, "c++");
    EXPECT_TRUE(block.closed);
    EXPECT_EQ(r.text.substr(block.start, block.length), L"int *p = **q; // `x`\n\n  indented");
    // One range per code line, so the empty line is tinted too.
    EXPECT_EQ(styled(r, Md::kCodeBlockStyle).size(), 3u);
    EXPECT_EQ(styled(r, Md::kBoldStyle), (std::vector<std::wstring>{L"b"}));
}

TEST_F(MarkdownRender, AnOpenFenceRunsToTheEndAsWhileStreaming) {
    const Md::Rendered r = Md::render(L"Here:\n~~~json\n{\"a\": 1,");
    EXPECT_EQ(r.text, L"Here:\n{\"a\": 1,");
    ASSERT_EQ(r.codeBlocks.size(), 1u);
    EXPECT_FALSE(r.codeBlocks[0].closed);
    EXPECT_EQ(r.codeBlocks[0].language, "json");
    EXPECT_EQ(r.text.substr(r.codeBlocks[0].start, r.codeBlocks[0].length), L"{\"a\": 1,");
    for (const newui::text::TextStyleRange& range : r.ranges) {
        EXPECT_LE(range.start + range.length, r.text.size());
    }
}

TEST_F(MarkdownRender, CarriageReturnsAreDropped) {
    EXPECT_EQ(Md::render(L"a\r\nb\r\n").text, L"a\nb\n");
}
