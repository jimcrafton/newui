#include "newui/piecetree.h"
#include "newui/win32/winheaders.h"
#include "newui/utils.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <random>
#include <thread>
#include <vector>

using newui::text::PieceTree;

namespace {
    struct RefBreak {
        std::size_t start;
        std::size_t length;
    };

    // The line-break rule, written the plain way against a std::u16string.
    std::vector<RefBreak> refBreaks(const std::u16string& s) {
        std::vector<RefBreak> out;
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == u'\r') {
                out.push_back({ i, i + 1 < s.size() && s[i + 1] == u'\n' ? std::size_t(2) : std::size_t(1) });
            } else if (s[i] == u'\n' && (i == 0 || s[i - 1] != u'\r')) {
                out.push_back({ i, 1 });
            }
        }
        return out;
    }

    std::vector<std::size_t> refLineStarts(const std::u16string& s) {
        std::vector<std::size_t> starts{ 0 };
        for (const RefBreak& b : refBreaks(s)) {
            starts.push_back(b.start + b.length);
        }
        return starts;
    }

    // Everything the tree answers, against the reference; a sample of offsets for the queries that
    // take one (all of them when the text is small).
    void expectMatches(const PieceTree& tree, const std::u16string& ref, std::mt19937& rng, const char* what) {
        SCOPED_TRACE(what);
        ASSERT_EQ(tree.length(), ref.size());
        ASSERT_TRUE(tree.validate());
        ASSERT_EQ(tree.str(), ref);

        const std::vector<std::size_t> starts = refLineStarts(ref);
        const std::vector<RefBreak> breaks = refBreaks(ref);
        ASSERT_EQ(tree.lineCount(), starts.size());
        for (std::size_t line = 0; line < starts.size(); ++line) {
            ASSERT_EQ(tree.lineStart(line), starts[line]) << "line " << line;
        }
        EXPECT_EQ(tree.lineStart(starts.size()), ref.size());
        EXPECT_EQ(tree.lineStart(starts.size() + 50), ref.size());

        std::vector<std::size_t> offsets;
        if (ref.size() <= 400) {
            for (std::size_t i = 0; i <= ref.size(); ++i) {
                offsets.push_back(i);
            }
        } else {
            for (int i = 0; i < 150; ++i) {
                offsets.push_back(rng() % (ref.size() + 1));
            }
            for (std::size_t i = 0; i < starts.size(); i += (starts.size() / 20) + 1) {
                for (int d = -2; d <= 2; ++d) {   // around the line starts, where the pairs are
                    const long long at = static_cast<long long>(starts[i]) + d;
                    if (at >= 0 && at <= static_cast<long long>(ref.size())) {
                        offsets.push_back(static_cast<std::size_t>(at));
                    }
                }
            }
        }
        for (std::size_t offset : offsets) {
            // The last line starting at or before offset.
            const std::size_t expectedLine = static_cast<std::size_t>(
                std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin()) - 1;
            ASSERT_EQ(tree.lineOfOffset(offset), expectedLine) << "offset " << offset;

            std::size_t terminator = 0;
            const std::size_t found = tree.findLineBreak(offset, &terminator);
            std::size_t expectedBreak = PieceTree::npos;
            std::size_t expectedLength = 0;
            const auto nextBreak = std::lower_bound(breaks.begin(), breaks.end(), offset,
                [](const RefBreak& b, std::size_t at) { return b.start < at; });
            if (nextBreak != breaks.end()) {
                expectedBreak = nextBreak->start;
                expectedLength = nextBreak->length;
            }
            ASSERT_EQ(found, expectedBreak) << "from " << offset;
            if (found != PieceTree::npos) {
                ASSERT_EQ(terminator, expectedLength);
            }

            ASSERT_EQ(tree.at(offset), offset < ref.size() ? ref[offset] : u'\0');
            const char16_t ch = u"ab \r\n"[rng() % 5];
            const std::size_t expectedFind = ref.find(ch, offset);
            ASSERT_EQ(tree.find(ch, offset), expectedFind == std::u16string::npos ? PieceTree::npos : expectedFind);

            const std::size_t length = rng() % 300;
            const auto rangeEnd = std::lower_bound(breaks.begin(), breaks.end(), offset + length,
                [](const RefBreak& b, std::size_t at) { return b.start < at; });
            const std::size_t expectedCount = static_cast<std::size_t>(rangeEnd - nextBreak);
            ASSERT_EQ(tree.countLineBreaks(offset, length), expectedCount) << "range " << offset << "+" << length;
            ASSERT_EQ(tree.substring(offset, length), ref.substr(offset < ref.size() ? offset : ref.size(), length));
            ASSERT_EQ(tree.count(ch, offset, length),
                static_cast<std::size_t>(std::count(ref.begin() + (offset < ref.size() ? offset : ref.size()),
                    ref.begin() + (offset + length < ref.size() ? offset + length : ref.size()), ch)));
        }

        // Against a lightly edited copy.
        std::u16string other = ref;
        if (!other.empty()) {
            other[rng() % other.size()] = u'#';
        }
        std::size_t prefix = 0;
        while (prefix < ref.size() && prefix < other.size() && ref[prefix] == other[prefix]) {
            ++prefix;
        }
        ASSERT_EQ(tree.commonPrefixLength(other), prefix);
        ASSERT_EQ(tree.equals(other), other == ref);
        ASSERT_TRUE(tree.equals(ref));
        std::size_t suffix = 0;
        while (suffix < ref.size() && suffix < other.size() && ref[ref.size() - 1 - suffix] == other[other.size() - 1 - suffix]) {
            ++suffix;
        }
        ASSERT_EQ(tree.commonSuffixLength(other, ref.size()), suffix);
        ASSERT_EQ(tree.commonSuffixLength(other, 3), suffix < 3 ? suffix : 3);
    }

    std::u16string randomText(std::mt19937& rng, std::size_t length) {
        static const char16_t alphabet[] = u"ab \r\n\r\nx";   // breaks are common, so pairs and lone '\r's are
        std::u16string s;
        for (std::size_t i = 0; i < length; ++i) {
            s += alphabet[rng() % (sizeof(alphabet) / sizeof(char16_t) - 1)];
        }
        return s;
    }
}

TEST(PieceTree, EmptyTreeAnswersSensibly) {
    PieceTree tree;
    EXPECT_TRUE(tree.empty());
    EXPECT_EQ(tree.length(), 0u);
    EXPECT_EQ(tree.pieceCount(), 0u);
    EXPECT_EQ(tree.at(0), u'\0');
    EXPECT_EQ(tree.str(), u"");
    EXPECT_EQ(tree.lineCount(), 1u);
    EXPECT_EQ(tree.lineStart(0), 0u);
    EXPECT_EQ(tree.lineStart(3), 0u);
    EXPECT_EQ(tree.lineOfOffset(9), 0u);
    EXPECT_EQ(tree.find(u'a'), PieceTree::npos);
    EXPECT_EQ(tree.findLineBreak(0), PieceTree::npos);
    EXPECT_TRUE(tree.equals(u""));
    EXPECT_TRUE(tree.validate());
}

TEST(PieceTree, BuildsFromTextAndReadsItBackAcrossBlocks) {
    std::u16string text;
    for (int i = 0; i < 1000; ++i) {
        text += u"line " + newui::utf8ToUtf16(std::to_string(i)) + u"\n";
    }
    PieceTree tree(text);
    EXPECT_GT(tree.pieceCount(), 3u);   // more than one block
    EXPECT_EQ(tree.length(), text.size());
    EXPECT_EQ(tree.str(), text);
    EXPECT_EQ(tree.at(0), u'l');
    EXPECT_EQ(tree.at(text.size() - 1), u'\n');
    EXPECT_EQ(tree.at(text.size()), u'\0');
    EXPECT_EQ(tree.substring(5000, 40), text.substr(5000, 40));
    EXPECT_EQ(tree.lineCount(), 1001u);
    EXPECT_TRUE(tree.validate());
}

TEST(PieceTree, InsertEraseAndReplaceClampLikeAString) {
    PieceTree tree(u"hello world");
    tree.insert(5, u",");
    EXPECT_EQ(tree.str(), u"hello, world");
    tree.erase(5, 1);
    EXPECT_EQ(tree.str(), u"hello world");
    tree.replace(6, 5, u"there");
    EXPECT_EQ(tree.str(), u"hello there");
    tree.insert(1000, u"!");
    EXPECT_EQ(tree.str(), u"hello there!");
    tree.erase(10, 1000);
    EXPECT_EQ(tree.str(), u"hello ther");
    tree.erase(1000, 5);
    EXPECT_EQ(tree.str(), u"hello ther");
    tree.replace(0, 0, u"");
    EXPECT_EQ(tree.str(), u"hello ther");
    tree.replace(0, 100, u"");
    EXPECT_TRUE(tree.empty());
    EXPECT_EQ(tree.pieceCount(), 0u);
    tree.insert(0, u"back");
    EXPECT_EQ(tree.str(), u"back");
    tree.clear();
    EXPECT_TRUE(tree.empty());
    EXPECT_TRUE(tree.validate());
}

TEST(PieceTree, TypingContinuesOnePieceInsteadOfMakingOnePerCharacter) {
    PieceTree tree(u"start");
    for (int i = 0; i < 1500; ++i) {
        tree.insert(tree.length(), std::u16string(1, u'a'));
    }
    EXPECT_EQ(tree.length(), 1505u);
    EXPECT_LE(tree.pieceCount(), 2u);

    // In the middle too: type, then keep typing where the caret moved to.
    PieceTree middle(u"headtail");
    for (int i = 0; i < 500; ++i) {
        middle.insert(4 + static_cast<std::size_t>(i), std::u16string(1, u'x'));
    }
    EXPECT_EQ(middle.str(), u"head" + std::u16string(500, u'x') + u"tail");
    EXPECT_LE(middle.pieceCount(), 4u);
    EXPECT_TRUE(middle.validate());
}

TEST(PieceTree, ACopyIsASnapshotEditsToTheOriginalNeverTouch) {
    PieceTree tree(u"one two three");
    const PieceTree before = tree;
    tree.replace(4, 3, u"2");
    tree.insert(0, u">> ");
    tree.erase(tree.length() - 5, 5);
    EXPECT_EQ(before.str(), u"one two three");
    EXPECT_EQ(tree.str(), u">> one 2 ");

    // Undo: put the old tree back, then edit from there.
    const PieceTree edited = tree;
    tree = before;
    tree.insert(3, u"!");
    EXPECT_EQ(tree.str(), u"one! two three");
    EXPECT_EQ(edited.str(), u">> one 2 ");
    EXPECT_TRUE(tree.validate());
    EXPECT_TRUE(edited.validate());
    EXPECT_TRUE(before.validate());
}

TEST(PieceTree, TypingAfterGoingBackToAnOlderTreeDoesNotCorruptTheNewerOne) {
    PieceTree lineage(u"abc");
    const PieceTree snapshotAbc = lineage;
    lineage.insert(3, u"def");
    const PieceTree snapshotAbcdef = lineage;   // its last piece ends where the block's used part does
    lineage = snapshotAbc;                      // undo
    lineage.insert(3, u"XYZ");                  // must not overwrite what snapshotAbcdef refers to
    EXPECT_EQ(lineage.str(), u"abcXYZ");
    EXPECT_EQ(snapshotAbcdef.str(), u"abcdef");
    EXPECT_EQ(snapshotAbc.str(), u"abc");
    EXPECT_TRUE(lineage.validate());
}

TEST(PieceTree, ACrLfSplitAcrossPiecesIsStillOneBreak) {
    // '\r' and '\n' typed separately, so they are different pieces.
    PieceTree tree(u"a\rb");
    EXPECT_EQ(tree.lineCount(), 2u);
    tree.insert(2, u"\n");   // "a\r\nb"
    EXPECT_EQ(tree.str(), u"a\r\nb");
    EXPECT_EQ(tree.lineCount(), 2u);
    EXPECT_EQ(tree.lineStart(1), 3u);
    EXPECT_EQ(tree.lineOfOffset(2), 0u);   // between them
    EXPECT_EQ(tree.lineOfOffset(3), 1u);
    std::size_t length = 0;
    EXPECT_EQ(tree.findLineBreak(0, &length), 1u);
    EXPECT_EQ(length, 2u);
    EXPECT_EQ(tree.countLineBreaks(0, 4), 1u);
    EXPECT_EQ(tree.countLineBreaks(2, 2), 0u);   // just the '\n' half

    tree.erase(2, 1);   // "a\rb": a lone '\r' again
    EXPECT_EQ(tree.lineCount(), 2u);
    EXPECT_EQ(tree.lineStart(1), 2u);
    EXPECT_TRUE(tree.validate());
}

TEST(PieceTree, FindLineBreakLooksInItsOwnPieceAndPastIt) {
    PieceTree tree(u"a\rb\r");
    tree.insert(4, u"\ncc");   // "a\rb\r\ncc", the pair in two pieces
    tree.insert(7, u"dd\nee");
    ASSERT_EQ(tree.str(), u"a\rb\r\nccdd\nee");
    std::size_t length = 0;
    EXPECT_EQ(tree.findLineBreak(0, &length), 1u);
    EXPECT_EQ(length, 1u);   // a lone '\r'
    EXPECT_EQ(tree.findLineBreak(2, &length), 3u);
    EXPECT_EQ(length, 2u);   // its '\n' is in the next piece
    EXPECT_EQ(tree.findLineBreak(4, &length), 9u);   // from that '\n': it is not a break itself
    EXPECT_EQ(length, 1u);
    EXPECT_EQ(tree.findLineBreak(5), 9u);
    EXPECT_EQ(tree.findLineBreak(10), PieceTree::npos);

    // A line longer than several blocks.
    std::u16string text(9000, u'x');
    text += u"\r\nend";
    EXPECT_EQ(PieceTree(text).findLineBreak(1, &length), 9000u);
    EXPECT_EQ(length, 2u);
}

TEST(PieceTree, ACrLfSplitAcrossBlocksIsStillOneBreak) {
    std::u16string text(2047, u'x');   // the '\r' is the last character of a block
    text += u"\r\ny";
    PieceTree tree(text);
    EXPECT_EQ(tree.lineCount(), 2u);
    EXPECT_EQ(tree.lineStart(1), 2049u);
    EXPECT_EQ(tree.lineOfOffset(2048), 0u);
    EXPECT_EQ(tree.lineOfOffset(2049), 1u);
    std::size_t length = 0;
    EXPECT_EQ(tree.findLineBreak(0, &length), 2047u);
    EXPECT_EQ(length, 2u);
    EXPECT_TRUE(tree.validate());
}

TEST(PieceTree, LinesEndAtBreaksAndAFinalBreakStartsAnEmptyLine) {
    PieceTree tree(u"ab\ncd\r\nef\rgh\n");
    EXPECT_EQ(tree.lineCount(), 5u);
    EXPECT_EQ(tree.lineStart(0), 0u);
    EXPECT_EQ(tree.lineStart(1), 3u);
    EXPECT_EQ(tree.lineStart(2), 7u);
    EXPECT_EQ(tree.lineStart(3), 10u);
    EXPECT_EQ(tree.lineStart(4), 13u);
    EXPECT_EQ(tree.lineStart(5), 13u);
    EXPECT_EQ(tree.lineOfOffset(13), 4u);
    EXPECT_EQ(tree.lineOfOffset(1000), 4u);
    EXPECT_EQ(PieceTree(u"a\r").lineCount(), 2u);
    EXPECT_EQ(PieceTree(u"a\r\r").lineCount(), 3u);
    EXPECT_EQ(PieceTree(u"\n\r").lineCount(), 3u);
}

TEST(PieceTree, RandomEditsMatchAStringOnEveryQuery) {
    for (unsigned seed = 1; seed <= 4; ++seed) {
        std::mt19937 rng(seed);
        std::u16string ref = randomText(rng, seed % 2 == 0 ? 6000 : 30);
        PieceTree tree(ref);
        expectMatches(tree, ref, rng, "initial");
        if (HasFatalFailure()) {
            return;
        }
        for (int step = 0; step < 800; ++step) {
            const unsigned op = rng() % 10;
            const std::size_t at = ref.empty() ? 0 : rng() % (ref.size() + 1);
            const std::size_t span = rng() % 4 == 0 ? rng() % 200 : rng() % 6;
            const std::u16string text = randomText(rng, rng() % 40 == 0 ? 2000 + rng() % 4000 : rng() % 12);
            if (op < 4) {
                tree.insert(at, text);
                ref.insert(at, text);
            } else if (op < 7) {
                tree.erase(at, span);
                ref.erase(at, span);
            } else {
                tree.replace(at, span, text);
                ref.replace(at, span < ref.size() - at ? span : ref.size() - at, text);
            }
            if (step % 25 == 0 || step < 40) {
                expectMatches(tree, ref, rng, "step");
                if (HasFatalFailure()) {
                    ADD_FAILURE() << "seed " << seed << " step " << step << " op " << op << " at " << at << " span " << span;
                    return;
                }
            } else {
                ASSERT_EQ(tree.length(), ref.size());
            }
        }
        expectMatches(tree, ref, rng, "final");
    }
}

TEST(PieceTree, ComparingWithAnotherTreeMatchesComparingStrings) {
    std::mt19937 rng(21);
    for (int round = 0; round < 300; ++round) {
        std::u16string refA = randomText(rng, rng() % 5000);
        PieceTree a(refA);
        PieceTree b = a;                      // shares everything with a
        std::u16string refB = refA;
        EXPECT_TRUE(a.sameAs(b));
        EXPECT_TRUE(a.equals(b));
        EXPECT_EQ(a.commonPrefixLength(b), refA.size());
        EXPECT_EQ(a.commonSuffixLength(b, refA.size()), refA.size());

        const int edits = static_cast<int>(rng() % 4);
        for (int e = 0; e < edits; ++e) {
            const std::size_t at = rng() % (refB.size() + 1);
            const std::size_t span = rng() % 30;
            const std::u16string text = randomText(rng, rng() % 30);
            b.replace(at, span, text);
            refB.replace(at, span < refB.size() - at ? span : refB.size() - at, text);
        }
        ASSERT_EQ(b.str(), refB);

        std::size_t prefix = 0;
        while (prefix < refA.size() && prefix < refB.size() && refA[prefix] == refB[prefix]) {
            ++prefix;
        }
        std::size_t suffix = 0;
        while (suffix < refA.size() && suffix < refB.size() && refA[refA.size() - 1 - suffix] == refB[refB.size() - 1 - suffix]) {
            ++suffix;
        }
        ASSERT_EQ(a.commonPrefixLength(b), prefix) << "round " << round;
        ASSERT_EQ(b.commonPrefixLength(a), prefix);
        ASSERT_EQ(a.commonSuffixLength(b, 1000000), suffix) << "round " << round;
        ASSERT_EQ(b.commonSuffixLength(a, 1000000), suffix);
        ASSERT_EQ(a.commonSuffixLength(b, 5), suffix < 5 ? suffix : 5);
        ASSERT_EQ(a.equals(b), refA == refB);

        // The same text built independently: equal, but not the same tree.
        const PieceTree rebuilt(refB);
        EXPECT_TRUE(b.equals(rebuilt));
        EXPECT_FALSE(b.sameAs(rebuilt) && !refB.empty());
    }
}

TEST(PieceTree, SnapshotsCanBeReadOnAnotherThreadWhileTheOriginalIsEdited) {
    std::mt19937 rng(7);
    std::u16string ref = randomText(rng, 20000);
    PieceTree tree(ref);
    const PieceTree snapshot = tree;
    const std::u16string expected = ref;

    std::atomic<bool> stop{ false };
    std::atomic<int> reads{ 0 };
    std::atomic<bool> ok{ true };
    std::thread reader([&]() {
        while (!stop) {
            if (snapshot.str() != expected || snapshot.lineCount() != refLineStarts(expected).size() || !snapshot.validate()) {
                ok = false;
            }
            ++reads;
        }
    });
    for (int i = 0; i < 2000; ++i) {
        tree.insert(rng() % (tree.length() + 1), randomText(rng, 1 + rng() % 8));
        if (i % 3 == 0 && tree.length() > 10) {
            tree.erase(rng() % (tree.length() - 5), 1 + rng() % 4);
        }
    }
    while (reads < 3) {
        std::this_thread::yield();
    }
    stop = true;
    reader.join();
    EXPECT_TRUE(ok);
    EXPECT_EQ(snapshot.str(), expected);
    EXPECT_TRUE(tree.validate());
}

TEST(PieceTree, AMultiMegabyteDocumentStaysBalancedThroughManyEdits) {
    std::mt19937 rng(11);
    std::u16string line = u"    int value = compute(alpha, beta, gamma); // a plausible line of C++\n";
    std::u16string ref;
    while (ref.size() < 2 * 1024 * 1024) {
        ref += line;
    }
    PieceTree tree(ref);
    EXPECT_TRUE(tree.validate());
    const std::size_t initialLines = tree.lineCount();
    for (int i = 0; i < 3000; ++i) {
        const std::size_t at = rng() % (ref.size() + 1);
        if (i % 3 == 0) {
            tree.erase(at, 40);
            ref.erase(at, 40);
        } else {
            tree.insert(at, u"x = 1;\r\n");
            ref.insert(at, u"x = 1;\r\n");
        }
    }
    EXPECT_TRUE(tree.validate());
    EXPECT_EQ(tree.length(), ref.size());
    EXPECT_EQ(tree.str(), ref);
    EXPECT_EQ(tree.lineCount(), refLineStarts(ref).size());
    EXPECT_NE(tree.lineCount(), initialLines);
    // Each edit adds a few pieces at most - nothing like one per character.
    EXPECT_LT(tree.pieceCount(), 2 * 1024 * 1024 / 2048 + 3000 * 3 + 10);
}

// Run with --gtest_also_run_disabled_tests to see the numbers.
TEST(PieceTree, DISABLED_Timings) {
    using clock = std::chrono::steady_clock;
    auto ms = [](clock::time_point a, clock::time_point b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    std::mt19937 rng(3);
    const std::u16string line = u"    int value = compute(alpha, beta, gamma); // a plausible line of C++\n";
    for (std::size_t megabytes : { 1u, 8u, 32u }) {
        std::u16string text;
        while (text.size() < megabytes * 1024 * 1024 / 2) {   // char16_t: 2 bytes each
            text += line;
        }
        auto t0 = clock::now();
        PieceTree tree(text);
        auto t1 = clock::now();
        for (int i = 0; i < 10000; ++i) {
            tree.insert(rng() % (tree.length() + 1), u"x");
        }
        auto t2 = clock::now();
        std::size_t sink = 0;
        for (int i = 0; i < 10000; ++i) {
            sink += tree.lineStart(rng() % tree.lineCount());
            sink += tree.lineOfOffset(rng() % tree.length());
        }
        auto t3 = clock::now();
        const PieceTree snapshot = tree;
        auto t4 = clock::now();
        std::u16string flat = tree.str();
        auto t5 = clock::now();
        std::u16string flatCopy = text;
        flatCopy.insert(flatCopy.size() / 2, u"x");
        auto t6 = clock::now();
        std::printf("%zu MB (%zu chars, %zu lines): build %.1f ms, 10000 random inserts %.1f ms (%.2f us each), "
            "10000 lineStart+lineOfOffset %.1f ms, snapshot %.4f ms, str() %.1f ms, pieces %zu; "
            "one std::u16string insert into the middle %.3f ms (sink %zu %zu)\n",
            megabytes, text.size(), tree.lineCount(), ms(t0, t1), ms(t1, t2), ms(t1, t2) * 1000.0 / 10000.0,
            ms(t2, t3), ms(t3, t4), ms(t4, t5), tree.pieceCount(), ms(t5, t6), sink, flat.size() + flatCopy.size());
    }
}
