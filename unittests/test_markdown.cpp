// Markdown::render: chat-reply markdown to plain text plus named style ranges.

#include "newui/markdown.h"

#include <gtest/gtest.h>

#include <string>

namespace {

class MarkdownRender : public ::testing::Test {
protected:
    using Md = newui::Markdown;

    // The text under each range of `style`, in order.
    static std::vector<std::u16string> styled(const Md::Rendered& r, const char* style) {
        std::vector<std::u16string> out;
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
    EXPECT_EQ(Md::render(u"Hello there.\nSecond line.").text, u"Hello there.\nSecond line.");
    EXPECT_EQ(Md::render(u"ends with a newline\n").text, u"ends with a newline\n");
    EXPECT_TRUE(Md::render(u"plain").ranges.empty());
    EXPECT_EQ(Md::render(u"").text, u"");
}

TEST_F(MarkdownRender, BlankLinesCollapseAndLeadingOnesGo) {
    EXPECT_EQ(Md::render(u"\n\nA\n\n\n\nB").text, u"A\n\nB");
}

TEST_F(MarkdownRender, InlineCodeBoldItalic) {
    const Md::Rendered r = Md::render(u"Use `std::move` with **care** and *thought*, or __this__ and _that_.");
    EXPECT_EQ(r.text, u"Use std::move with care and thought, or this and that.");
    EXPECT_EQ(styled(r, Md::kCodeStyle), (std::vector<std::u16string>{u"std::move"}));
    EXPECT_EQ(styled(r, Md::kBoldStyle), (std::vector<std::u16string>{u"care", u"this"}));
    EXPECT_EQ(styled(r, Md::kItalicStyle), (std::vector<std::u16string>{u"thought", u"that"}));
}

TEST_F(MarkdownRender, MarkersThatDoNotCloseStayAsWritten) {
    EXPECT_EQ(Md::render(u"a * b * c").text, u"a * b * c");
    EXPECT_EQ(Md::render(u"2*3 and **unclosed").text, u"2*3 and **unclosed");
    EXPECT_EQ(Md::render(u"snake_case_name and file_name.cpp").text, u"snake_case_name and file_name.cpp");
    EXPECT_EQ(Md::render(u"a `tick").text, u"a `tick");
    EXPECT_TRUE(Md::render(u"snake_case_name").ranges.empty());
}

TEST_F(MarkdownRender, CodeSpansKeepTheirInsidesLiteral) {
    const Md::Rendered r = Md::render(u"``a `b` c`` and `**not bold**`");
    EXPECT_EQ(r.text, u"a `b` c and **not bold**");
    EXPECT_TRUE(styled(r, Md::kBoldStyle).empty());
    EXPECT_EQ(styled(r, Md::kCodeStyle).size(), 2u);
}

TEST_F(MarkdownRender, EscapesShowTheCharacter) {
    EXPECT_EQ(Md::render(u"\\*not italic\\* and C:\\path").text, u"*not italic* and C:\\path");
}

TEST_F(MarkdownRender, BoldCanHoldItalic) {
    const Md::Rendered r = Md::render(u"**very *much* so**");
    EXPECT_EQ(r.text, u"very much so");
    EXPECT_EQ(styled(r, Md::kBoldStyle), (std::vector<std::u16string>{u"very much so"}));
    EXPECT_EQ(styled(r, Md::kItalicStyle), (std::vector<std::u16string>{u"much"}));
}

TEST_F(MarkdownRender, Links) {
    const Md::Rendered r = Md::render(u"See [the docs](https://example.com/a) or <https://x.org> or https://y.org/p.");
    EXPECT_EQ(r.text, u"See the docs or https://x.org or https://y.org/p.");
    ASSERT_EQ(r.links.size(), 3u);
    EXPECT_EQ(r.links[0].target, "https://example.com/a");
    EXPECT_EQ(r.text.substr(r.links[0].start, r.links[0].length), u"the docs");
    EXPECT_EQ(r.links[1].target, "https://x.org");
    EXPECT_EQ(r.links[2].target, "https://y.org/p");   // the full stop is not part of it
    EXPECT_EQ(styled(r, Md::kLinkStyle).size(), 3u);
}

TEST_F(MarkdownRender, HeadingsRulesAndQuotes) {
    const Md::Rendered r = Md::render(u"## Plan ##\ntext\n---\n> quoted *bit*");
    const std::u16string rule(Md::kRuleLength, Md::kRule);
    EXPECT_EQ(r.text, u"Plan\ntext\n" + rule + u"\n  quoted bit");
    EXPECT_EQ(styled(r, Md::kHeadingStyle), (std::vector<std::u16string>{u"Plan"}));
    EXPECT_EQ(styled(r, Md::kQuoteStyle), (std::vector<std::u16string>{u"  quoted bit"}));
    EXPECT_EQ(styled(r, Md::kItalicStyle), (std::vector<std::u16string>{u"bit"}));
    EXPECT_EQ(Md::render(u"#hashtag").text, u"#hashtag");   // no space: not a heading
}

TEST_F(MarkdownRender, ListsGetBulletsNumbersAndNesting) {
    const Md::Rendered r = Md::render(u"- one\n  * nested `x`\n1. first\n10) tenth");
    const std::u16string bullet(1, Md::kBullet);
    EXPECT_EQ(r.text, bullet + u" one\n  " + bullet + u" nested x\n1. first\n10) tenth");
    EXPECT_EQ(styled(r, Md::kMarkerStyle), (std::vector<std::u16string>{bullet, bullet, u"1.", u"10)"}));
    EXPECT_EQ(Md::render(u"-not a list").text, u"-not a list");
}

TEST_F(MarkdownRender, FencedCodeIsVerbatimAndRecorded) {
    const Md::Rendered r = Md::render(u"Before:\n```C++ title\nint *p = **q; // `x`\n\n  indented\n```\nAfter **b**");
    EXPECT_EQ(r.text, u"Before:\nint *p = **q; // `x`\n\n  indented\nAfter b");
    ASSERT_EQ(r.codeBlocks.size(), 1u);
    const Md::CodeBlock& block = r.codeBlocks[0];
    EXPECT_EQ(block.language, "c++");
    EXPECT_TRUE(block.closed);
    EXPECT_EQ(r.text.substr(block.start, block.length), u"int *p = **q; // `x`\n\n  indented");
    // One range per code line, so the empty line is tinted too.
    EXPECT_EQ(styled(r, Md::kCodeBlockStyle).size(), 3u);
    EXPECT_EQ(styled(r, Md::kBoldStyle), (std::vector<std::u16string>{u"b"}));
}

TEST_F(MarkdownRender, AnOpenFenceRunsToTheEndAsWhileStreaming) {
    const Md::Rendered r = Md::render(u"Here:\n~~~json\n{\"a\": 1,");
    EXPECT_EQ(r.text, u"Here:\n{\"a\": 1,");
    ASSERT_EQ(r.codeBlocks.size(), 1u);
    EXPECT_FALSE(r.codeBlocks[0].closed);
    EXPECT_EQ(r.codeBlocks[0].language, "json");
    EXPECT_EQ(r.text.substr(r.codeBlocks[0].start, r.codeBlocks[0].length), u"{\"a\": 1,");
    for (const newui::text::TextStyleRange& range : r.ranges) {
        EXPECT_LE(range.start + range.length, r.text.size());
    }
}

TEST_F(MarkdownRender, CarriageReturnsAreDropped) {
    EXPECT_EQ(Md::render(u"a\r\nb\r\n").text, u"a\nb\n");
}
