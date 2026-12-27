#include "newui/text.h"
#include "newui/win32/winheaders.h"
#include "newui/utils.h"

#include "newui/font.h"
#include "newui/subview.h"
#include "newui/uicolormanager.h"

#include <d2d1.h>
#include <dwrite.h>
#include <psapi.h>

#include <gtest/gtest.h>

#include "testowner.h"

#include <any>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

using newui::text::Caret;
using newui::text::CharChangeKind;
using newui::text::DirectWriteResources;
using newui::text::TextInputTraits;
using newui::text::TextLayoutEngine;
using newui::text::TextModel;
using newui::text::TextPosition;
using newui::text::TextRange;
using newui::text::TextRenderer;
using newui::text::TextFold;
using newui::text::TextFontRun;
using newui::text::TextSelection;
using newui::text::TextStorage;

namespace {

// Reads back the alpha channel at (x, y) from a BLImage already painted
// into - same pattern test_viewstyle.cpp's LabelStyle/ThemedViewStyle
// tests already use to verify real rendered output rather than just
// "didn't crash".
uint8_t AlphaAt(BLImage& image, int x, int y) {
    BLImageData data;
    image.get_data(&data);
    const uint8_t* base = static_cast<const uint8_t*>(data.pixel_data);
    const uint32_t* row = reinterpret_cast<const uint32_t*>(base + y * data.stride);
    return uint8_t(row[x] >> 24);
}

}  // namespace

TEST(TextPosition, DefaultConstructedIsInvalid) {
    TextPosition pos;
    EXPECT_FALSE(pos.isValid());
    EXPECT_EQ(pos.offset(), TextPosition::Invalid);
}

TEST(TextPosition, ExplicitOffsetIsValid) {
    TextPosition pos(5);
    EXPECT_TRUE(pos.isValid());
    EXPECT_EQ(pos.offset(), 5u);
}

TEST(TextPosition, SetOffsetUpdatesValue) {
    TextPosition pos(5);
    pos.setOffset(9);
    EXPECT_EQ(pos.offset(), 9u);
}

TEST(TextPosition, ComparisonOperatorsOrderByOffset) {
    TextPosition a(3);
    TextPosition b(7);
    TextPosition c(7);

    EXPECT_TRUE(a < b);
    EXPECT_TRUE(a <= b);
    EXPECT_TRUE(b > a);
    EXPECT_TRUE(b >= a);
    EXPECT_TRUE(b == c);
    EXPECT_FALSE(b != c);
    EXPECT_TRUE(a != b);
}

TEST(TextRange, DefaultConstructedIsInvalidAndEmpty) {
    TextRange range;
    EXPECT_FALSE(range.isValid());
    EXPECT_TRUE(range.isEmpty());
    EXPECT_EQ(range.start(), TextRange::Invalid);
    EXPECT_EQ(range.length(), 0u);
}

TEST(TextRange, StartLengthConstructorComputesEnd) {
    TextRange range(4, 6);
    EXPECT_TRUE(range.isValid());
    EXPECT_FALSE(range.isEmpty());
    EXPECT_EQ(range.start(), 4u);
    EXPECT_EQ(range.length(), 6u);
    EXPECT_EQ(range.end(), 10u);
}

TEST(TextRange, ZeroLengthRangeIsAnOrdinaryEmptyRangeNotInvalid) {
    // A caret with no selection - length() == 0 at a valid start(), not
    // the same thing as a default-constructed (start() == Invalid) range.
    TextRange caret(4, 0);
    EXPECT_TRUE(caret.isValid());
    EXPECT_TRUE(caret.isEmpty());
    EXPECT_EQ(caret.end(), 4u);
}

TEST(TextRange, ContainsChecksHalfOpenInterval) {
    TextRange range(4, 6);  // [4, 10)
    EXPECT_FALSE(range.contains(3));
    EXPECT_TRUE(range.contains(4));
    EXPECT_TRUE(range.contains(9));
    EXPECT_FALSE(range.contains(10));
}

TEST(TextRange, EqualityComparesStartAndLength) {
    EXPECT_EQ(TextRange(2, 3), TextRange(2, 3));
    EXPECT_NE(TextRange(2, 3), TextRange(2, 4));
    EXPECT_NE(TextRange(2, 3), TextRange(3, 3));
}

TEST(TextInputTraits, DefaultsAreEditableInsecureUnlimited) {
    TextInputTraits traits;
    EXPECT_FALSE(traits.isSecureTextEntry());
    EXPECT_FALSE(traits.isReadOnly());
    EXPECT_EQ(traits.maxLength(), 0u);
}

TEST(TextInputTraits, SettersUpdateTheirOwnField) {
    TextInputTraits traits;
    traits.setSecureTextEntry(true);
    traits.setReadOnly(true);
    traits.setMaxLength(140);

    EXPECT_TRUE(traits.isSecureTextEntry());
    EXPECT_TRUE(traits.isReadOnly());
    EXPECT_EQ(traits.maxLength(), 140u);
}

TEST(TextStorage, DefaultConstructedIsEmpty) {
    TextStorage storage;
    EXPECT_TRUE(storage.empty());
    EXPECT_EQ(storage.length(), 0u);
    EXPECT_EQ(storage.text(), u"");
}

TEST(TextStorage, ConstructedFromStringHoldsItDirectly) {
    TextStorage storage(u"hello");
    EXPECT_FALSE(storage.empty());
    EXPECT_EQ(storage.length(), 5u);
    EXPECT_EQ(storage.text(), u"hello");
}

TEST(TextStorage, SetTextReplacesWholeContent) {
    TextStorage storage(u"hello");
    storage.setText(u"goodbye");
    EXPECT_EQ(storage.text(), u"goodbye");
    EXPECT_EQ(storage.length(), 7u);
}

TEST(TextStorage, AtReturnsCharacterAtOffset) {
    TextStorage storage(u"hello");
    EXPECT_EQ(storage.at(0), u'h');
    EXPECT_EQ(storage.at(4), u'o');
}

TEST(TextStorage, AtReturnsNulCharacterForOutOfRangeOffsetRatherThanThrowing) {
    TextStorage storage(u"hello");
    EXPECT_EQ(storage.at(5), u'\0');
    EXPECT_EQ(storage.at(1000), u'\0');
}

TEST(TextStorage, SubstringExtractsRequestedRange) {
    TextStorage storage(u"hello world");
    EXPECT_EQ(storage.substring(TextRange(6, 5)), u"world");
    EXPECT_EQ(storage.substring(TextRange(0, 5)), u"hello");
}

TEST(TextStorage, SubstringClampsARangeThatRunsPastTheEnd) {
    TextStorage storage(u"hello");
    EXPECT_EQ(storage.substring(TextRange(3, 100)), u"lo");
}

TEST(TextStorage, SubstringOfARangeEntirelyPastTheEndIsEmpty) {
    TextStorage storage(u"hello");
    EXPECT_EQ(storage.substring(TextRange(10, 5)), u"");
}

TEST(TextStorage, InsertAtOffsetSplicesTextIn) {
    TextStorage storage(u"hlo");
    storage.insert(1, u"el");
    EXPECT_EQ(storage.text(), u"hello");
}

TEST(TextStorage, InsertAtStartPrepends) {
    TextStorage storage(u"world");
    storage.insert(0, u"hello ");
    EXPECT_EQ(storage.text(), u"hello world");
}

TEST(TextStorage, InsertAtEndAppends) {
    TextStorage storage(u"hello");
    storage.insert(storage.length(), u" world");
    EXPECT_EQ(storage.text(), u"hello world");
}

TEST(TextStorage, InsertAtOffsetPastEndClampsToEnd) {
    TextStorage storage(u"hello");
    storage.insert(1000, u"!");
    EXPECT_EQ(storage.text(), u"hello!");
}

TEST(TextStorage, RemoveDeletesTheGivenRange) {
    TextStorage storage(u"hello world");
    storage.remove(TextRange(5, 6));  // " world"
    EXPECT_EQ(storage.text(), u"hello");
}

TEST(TextStorage, RemoveClampsARangeThatRunsPastTheEnd) {
    TextStorage storage(u"hello");
    storage.remove(TextRange(3, 100));
    EXPECT_EQ(storage.text(), u"hel");
}

TEST(TextStorage, RemoveOfARangeEntirelyPastTheEndIsANoOp) {
    TextStorage storage(u"hello");
    storage.remove(TextRange(10, 5));
    EXPECT_EQ(storage.text(), u"hello");
}

TEST(TextStorage, ReplaceSwapsTheGivenRangeForNewText) {
    TextStorage storage(u"hello world");
    storage.replace(TextRange(6, 5), u"there");
    EXPECT_EQ(storage.text(), u"hello there");
}

TEST(TextStorage, ReplaceWithLongerTextGrowsStorage) {
    TextStorage storage(u"hi");
    storage.replace(TextRange(0, 2), u"hello");
    EXPECT_EQ(storage.text(), u"hello");
}

TEST(TextStorage, ReplaceWithEmptyRangeActsAsInsert) {
    TextStorage storage(u"hed");
    storage.replace(TextRange(1, 0), u"ell");
    EXPECT_EQ(storage.text(), u"helled");
}

TEST(TextStorage, AppendToAddsTheClampedRangeToWhatIsThere) {
    TextStorage storage(u"hello world");
    std::u16string out = u">";
    storage.appendTo(TextRange(6, 5), out);
    storage.appendTo(TextRange(9, 100), out);   // clamped
    storage.appendTo(TextRange(50, 5), out);    // past the end: nothing
    EXPECT_EQ(out, u">worldld");
}

TEST(TextStorage, FindLocatesTheFirstMatchFromAnOffset) {
    TextStorage storage(u"a\nb\nc");
    EXPECT_EQ(storage.find(u'\n'), 1u);
    EXPECT_EQ(storage.find(u'\n', 2), 3u);
    EXPECT_EQ(storage.find(u'\n', 4), TextStorage::npos);
    EXPECT_EQ(storage.find(u'z'), TextStorage::npos);
    EXPECT_EQ(storage.find(u'a', 1000), TextStorage::npos);
}

TEST(TextStorage, CountCountsWithinTheClampedRange) {
    TextStorage storage(u"a\nb\nc\n");
    EXPECT_EQ(storage.count(u'\n', TextRange(0, 6)), 3u);
    EXPECT_EQ(storage.count(u'\n', TextRange(2, 2)), 1u);
    EXPECT_EQ(storage.count(u'\n', TextRange(0, 100)), 3u);
    EXPECT_EQ(storage.count(u'\n', TextRange(100, 5)), 0u);
}

TEST(TextStorage, ForEachChunkVisitsTheWholeRangeInOrder) {
    TextStorage storage(u"hello world");
    std::u16string seen;
    storage.forEachChunk(TextRange(3, 100), [&](const char16_t* data, size_t length) { seen.append(data, length); });
    EXPECT_EQ(seen, u"lo world");

    int calls = 0;
    storage.forEachChunk(TextRange(50, 5), [&](const char16_t*, size_t) { ++calls; });
    EXPECT_EQ(calls, 0);
}

TEST(TextStorage, EqualsAndCommonPrefixAndSuffixCompareWithoutCopying) {
    TextStorage storage(u"hello world");
    EXPECT_TRUE(storage.equals(u"hello world"));
    EXPECT_FALSE(storage.equals(u"hello worle"));
    EXPECT_EQ(storage.commonPrefixLength(u"hello there"), 6u);
    EXPECT_EQ(storage.commonPrefixLength(u"hello"), 5u);
    EXPECT_EQ(storage.commonPrefixLength(u"xyz"), 0u);
    EXPECT_EQ(storage.commonSuffixLength(u"jello world", 100), 10u);
    EXPECT_EQ(storage.commonSuffixLength(u"jello world", 4), 4u);   // limited
    EXPECT_EQ(storage.commonSuffixLength(u"xyz", 100), 0u);
    EXPECT_EQ(storage.commonSuffixLength(u"world", 100), 5u);
}

TEST(TextStorage, EmptyStorageHasOneEmptyLine) {
    TextStorage storage;
    EXPECT_EQ(storage.lineCount(), 1u);
    EXPECT_EQ(storage.lineStart(0), 0u);
    EXPECT_EQ(storage.lineOfOffset(0), 0u);
    EXPECT_EQ(storage.lineOfOffset(50), 0u);
}

TEST(TextStorage, LinesEndAtNewlineAndAFinalNewlineStartsAnEmptyLine) {
    TextStorage storage(u"ab\ncd\n");
    EXPECT_EQ(storage.lineCount(), 3u);
    EXPECT_EQ(storage.lineStart(0), 0u);
    EXPECT_EQ(storage.lineStart(1), 3u);
    EXPECT_EQ(storage.lineStart(2), 6u);
    EXPECT_EQ(storage.lineStart(3), 6u);   // past the last: length()
    EXPECT_EQ(storage.lineOfOffset(0), 0u);
    EXPECT_EQ(storage.lineOfOffset(2), 0u);   // the '\n' itself is on line 0
    EXPECT_EQ(storage.lineOfOffset(3), 1u);
    EXPECT_EQ(storage.lineOfOffset(6), 2u);
    EXPECT_EQ(storage.lineOfOffset(1000), 2u);
}

TEST(TextStorage, CrLfIsOneBreakAndALoneCrIsABreakToo) {
    TextStorage storage(u"a\r\nb\rc\r\nd");
    EXPECT_EQ(storage.lineCount(), 4u);
    EXPECT_EQ(storage.lineStart(1), 3u);
    EXPECT_EQ(storage.lineStart(2), 5u);
    EXPECT_EQ(storage.lineStart(3), 8u);
    EXPECT_EQ(storage.lineOfOffset(2), 0u);   // between the '\r' and '\n': still line 0
    EXPECT_EQ(storage.lineOfOffset(4), 1u);   // the lone '\r'
    EXPECT_EQ(storage.lineOfOffset(5), 2u);
}

TEST(TextStorage, ATrailingCrStartsAnEmptyLineAndCrCrIsTwoBreaks) {
    EXPECT_EQ(TextStorage(u"a\r").lineCount(), 2u);
    EXPECT_EQ(TextStorage(u"a\r\r").lineCount(), 3u);
    EXPECT_EQ(TextStorage(u"a\r\n\r\n").lineCount(), 3u);
    EXPECT_EQ(TextStorage(u"\n\r").lineCount(), 3u);
}

TEST(TextStorage, FindLineBreakReportsTheBreakAndItsLength) {
    TextStorage storage(u"ab\r\ncd\ref\ngh");
    size_t length = 0;
    EXPECT_EQ(storage.findLineBreak(0, &length), 2u);
    EXPECT_EQ(length, 2u);   // "\r\n"
    EXPECT_EQ(storage.findLineBreak(4, &length), 6u);
    EXPECT_EQ(length, 1u);   // a lone '\r'
    EXPECT_EQ(storage.findLineBreak(7, &length), 9u);
    EXPECT_EQ(length, 1u);   // '\n'
    EXPECT_EQ(storage.findLineBreak(10), TextStorage::npos);
    EXPECT_EQ(TextStorage(u"end\r").findLineBreak(0, &length), 3u);
    EXPECT_EQ(length, 1u);   // a '\r' at the very end has nothing to pair with
}

TEST(TextStorage, CountLineBreaksCountsACrLfOnceAndOnlyBreaksStartingInRange) {
    TextStorage storage(u"a\r\nb\rc\nd");
    EXPECT_EQ(storage.countLineBreaks(TextRange(0, 100)), 3u);
    EXPECT_EQ(storage.countLineBreaks(TextRange(0, 2)), 1u);    // "a\r": the break starts inside
    EXPECT_EQ(storage.countLineBreaks(TextRange(2, 1)), 0u);    // just the '\n' half of a "\r\n"
    EXPECT_EQ(storage.countLineBreaks(TextRange(3, 5)), 2u);
    EXPECT_EQ(storage.countLineBreaks(TextRange(100, 5)), 0u);
}

TEST(TextStorage, TheLineIndexFollowsEdits) {
    TextStorage storage(u"one\ntwo");
    EXPECT_EQ(storage.lineCount(), 2u);
    storage.insert(3, u"\nand a half");
    EXPECT_EQ(storage.lineCount(), 3u);
    EXPECT_EQ(storage.lineStart(2), 15u);
    storage.remove(TextRange(3, 11));
    EXPECT_EQ(storage.lineCount(), 2u);
    storage.setText(u"x");
    EXPECT_EQ(storage.lineCount(), 1u);
    storage.replace(TextRange(0, 1), u"\n\n\n");
    EXPECT_EQ(storage.lineCount(), 4u);
}

TEST(Caret, DefaultConstructedIsInactiveAndNotVisible) {
    Caret caret;
    EXPECT_FALSE(caret.isActive());
    EXPECT_FALSE(caret.isVisible());
}

TEST(Caret, SetPositionUpdatesPosition) {
    Caret caret;
    caret.setPosition(TextPosition(7));
    EXPECT_EQ(caret.position(), TextPosition(7));
}

TEST(Caret, ColorGetterSetterRoundTrips) {
    Caret caret;
    newui::Color red(1.0f, 0.0f, 0.0f, 1.0f);
    caret.setColor(red);
    EXPECT_EQ(caret.color().r, red.r);
    EXPECT_EQ(caret.color().g, red.g);
    EXPECT_EQ(caret.color().b, red.b);
    EXPECT_EQ(caret.color().a, red.a);
}

TEST(Caret, StopWhenNotActiveIsANoOp) {
    Caret caret;
    caret.stop();
    EXPECT_FALSE(caret.isActive());
}

TEST(Caret, StartMakesItActiveAndVisible) {
    auto [runLoopPtr, loopThread] = newui::RunLoop::runThreaded();
    newui::RunLoop& runLoop = *runLoopPtr;
    runLoop.waitForStart();

    Caret caret;
    std::mutex mutex;
    std::condition_variable cv;
    bool started = false;

    runLoop.post([&]() {
        // interval(0) disables the blink timer entirely - stays solidly
        // active/visible with no blink race to synchronize against,
        // ideal for a deterministic check.
        caret.start(runLoop, std::chrono::milliseconds(0));
        {
            std::lock_guard<std::mutex> lock(mutex);
            started = true;
        }
        cv.notify_all();
        });

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(5), [&] { return started; }));
    }

    EXPECT_TRUE(caret.isActive());
    EXPECT_TRUE(caret.isVisible());

    runLoop.post([&]() { caret.stop(); });
    runLoop.quit();
    loopThread.join();
}

TEST(Caret, SecondStartWhileAlreadyActiveIsANoOp) {
    auto [runLoopPtr, loopThread] = newui::RunLoop::runThreaded();
    newui::RunLoop& runLoop = *runLoopPtr;
    runLoop.waitForStart();

    Caret caret;
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;

    runLoop.post([&]() {
        caret.start(runLoop, std::chrono::milliseconds(0));
        // A second start() while already active must be a no-op, not a
        // second independent timer - otherwise a single stop() below
        // would leave one of the two still running.
        caret.start(runLoop, std::chrono::milliseconds(15));
        caret.stop();
        {
            std::lock_guard<std::mutex> lock(mutex);
            done = true;
        }
        cv.notify_all();
        });

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(5), [&] { return done; }));
    }

    EXPECT_FALSE(caret.isActive());

    runLoop.quit();
    loopThread.join();
}

TEST(Caret, StopMakesItInactiveAndNotVisible) {
    auto [runLoopPtr, loopThread] = newui::RunLoop::runThreaded();
    newui::RunLoop& runLoop = *runLoopPtr;
    runLoop.waitForStart();

    Caret caret;
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;

    runLoop.post([&]() {
        caret.start(runLoop, std::chrono::milliseconds(15));
        caret.stop();
        {
            std::lock_guard<std::mutex> lock(mutex);
            done = true;
        }
        cv.notify_all();
        });

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(5), [&] { return done; }));
    }

    EXPECT_FALSE(caret.isActive());
    EXPECT_FALSE(caret.isVisible());

    runLoop.quit();
    loopThread.join();
}

TEST(Caret, BlinksBetweenVisibleAndHiddenOverTime) {
    auto [runLoopPtr, loopThread] = newui::RunLoop::runThreaded();
    newui::RunLoop& runLoop = *runLoopPtr;
    runLoop.waitForStart();

    Caret caret;
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<bool> samples;
    constexpr size_t kSampleCount = 8;

    runLoop.post([&]() {
        caret.start(runLoop, std::chrono::milliseconds(15));
        // Samples caret.isVisible() from this same loop thread - visible_
        // is only ever mutated by the blink timer, which also fires here,
        // so this never races the timer the way reading it from the test
        // thread directly would.
        runLoop.postDelayed(std::chrono::milliseconds(10), [&]() {
            std::lock_guard<std::mutex> lock(mutex);
            samples.push_back(caret.isVisible());
            bool done = samples.size() >= kSampleCount;
            if (done) {
                cv.notify_all();
            }
            return done;
            });
        });

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(5),
            [&] { return samples.size() >= kSampleCount; }));
    }

    bool sawVisible = false;
    bool sawHidden = false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (bool visible : samples) {
            if (visible) {
                sawVisible = true;
            } else {
                sawHidden = true;
            }
        }
    }
    // 15ms blink interval, sampled every 10ms for kSampleCount samples
    // (80ms total) - several toggles are expected in that window, so
    // both states should show up rather than this happening to catch
    // only one phase.
    EXPECT_TRUE(sawVisible);
    EXPECT_TRUE(sawHidden);

    runLoop.post([&]() { caret.stop(); });
    runLoop.quit();
    loopThread.join();
}

TEST(Caret, OnVisibilityChangedFiresOnEachBlinkTick) {
    // Regression test: onVisibilityChanged didn't exist at first - the
    // blink timer flipped isVisible() with nothing to tell an owning
    // control to repaint, so a blinking caret only visibly updated when
    // something *else* (e.g. a mouse-hover repaint) incidentally
    // repainted it too (confirmed live via examples/controls1.cpp - the
    // caret only blinked while the mouse was moving).
    auto [runLoopPtr, loopThread] = newui::RunLoop::runThreaded();
    newui::RunLoop& runLoop = *runLoopPtr;
    runLoop.waitForStart();

    Caret caret;
    std::mutex mutex;
    std::condition_variable cv;
    int changedCount = 0;
    constexpr int kExpectedTicks = 3;

    caret.onVisibilityChanged.add([&](Caret&) {
        std::lock_guard<std::mutex> lock(mutex);
        ++changedCount;
        if (changedCount >= kExpectedTicks) {
            cv.notify_all();
        }
        return newui::SyncReturn::Handled;
        });

    runLoop.post([&]() {
        caret.start(runLoop, std::chrono::milliseconds(15));
        });

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(5),
            [&] { return changedCount >= kExpectedTicks; }));
    }

    runLoop.post([&]() { caret.stop(); });
    runLoop.quit();
    loopThread.join();
}

TEST(Caret, DrawDoesNothingWhenNotVisible) {
    Caret caret;  // never start()ed - isVisible() stays false
    ASSERT_FALSE(caret.isVisible());

    BLImage image(20, 20, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.clear_all();
    caret.draw(ctx, newui::Point(5.0f, 2.0f), 16.0f);
    ctx.end();

    EXPECT_EQ(AlphaAt(image, 5, 10), 0);
}

TEST(Caret, DrawPaintsASystemWidthBarWhenVisible) {
    auto [runLoopPtr, loopThread] = newui::RunLoop::runThreaded();
    newui::RunLoop& runLoop = *runLoopPtr;
    runLoop.waitForStart();

    Caret caret;
    std::mutex mutex;
    std::condition_variable cv;
    bool started = false;

    runLoop.post([&]() {
        caret.start(runLoop, std::chrono::milliseconds(0));  // solidly visible, no blink race
        {
            std::lock_guard<std::mutex> lock(mutex);
            started = true;
        }
        cv.notify_all();
        });

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(5), [&] { return started; }));
    }

    BLImage image(20, 20, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.clear_all();
    caret.draw(ctx, newui::Point(5.0f, 2.0f), 16.0f);
    ctx.end();

    EXPECT_GT(AlphaAt(image, 5, 10), 0);
    // Well clear of even a widened (accessibility) caret bar.
    EXPECT_EQ(AlphaAt(image, 15, 10), 0);

    runLoop.post([&]() { caret.stop(); });
    runLoop.quit();
    loopThread.join();
}

TEST(TextSelection, DefaultIsEmpty) {
    TextSelection selection;
    EXPECT_TRUE(selection.isEmpty());
    EXPECT_TRUE(selection.ranges().empty());
}

TEST(TextSelection, SetRangeReplacesAnyExistingRanges) {
    TextSelection selection;
    selection.addRange(TextRange(0, 3));
    selection.setRange(TextRange(5, 2));
    ASSERT_EQ(selection.ranges().size(), 1u);
    EXPECT_EQ(selection.ranges()[0], TextRange(5, 2));
}

TEST(TextSelection, AddRangeAppendsAlongsideExisting) {
    TextSelection selection;
    selection.addRange(TextRange(0, 3));
    selection.addRange(TextRange(5, 2));
    ASSERT_EQ(selection.ranges().size(), 2u);
    EXPECT_EQ(selection.ranges()[0], TextRange(0, 3));
    EXPECT_EQ(selection.ranges()[1], TextRange(5, 2));
}

TEST(TextSelection, ClearEmptiesEveryRange) {
    TextSelection selection;
    selection.setRange(TextRange(0, 3));
    selection.clear();
    EXPECT_TRUE(selection.isEmpty());
}

TEST(TextSelection, ContainsChecksEveryRange) {
    TextSelection selection;
    selection.addRange(TextRange(0, 3));   // [0, 3)
    selection.addRange(TextRange(10, 5));  // [10, 15)

    EXPECT_TRUE(selection.contains(0));
    EXPECT_TRUE(selection.contains(2));
    EXPECT_FALSE(selection.contains(3));
    EXPECT_TRUE(selection.contains(12));
    EXPECT_FALSE(selection.contains(20));
}

TEST(TextSelection, ColorGetterSetterRoundTrips) {
    TextSelection selection;
    newui::Color green(0.0f, 1.0f, 0.0f, 0.5f);
    selection.setColor(green);
    EXPECT_EQ(selection.color().r, green.r);
    EXPECT_EQ(selection.color().g, green.g);
    EXPECT_EQ(selection.color().b, green.b);
    EXPECT_EQ(selection.color().a, green.a);
}

TEST(TextSelection, DefaultColorMatchesTheLiveSystemHighlightColor) {
    TextSelection selection;
    newui::Color expected = newui::UIColorManager::colorFor(newui::UIColorRole::HighlightBackground);
    EXPECT_EQ(selection.color().r, expected.r);
    EXPECT_EQ(selection.color().g, expected.g);
    EXPECT_EQ(selection.color().b, expected.b);
    EXPECT_EQ(selection.color().a, expected.a);
}

TEST(TextSelection, ResetColorRevertsToTheLiveSystemDefault) {
    TextSelection selection;
    selection.setColor(newui::Color(0.0f, 1.0f, 0.0f, 0.5f));
    selection.resetColor();

    newui::Color expected = newui::UIColorManager::colorFor(newui::UIColorRole::HighlightBackground);
    EXPECT_EQ(selection.color().r, expected.r);
    EXPECT_EQ(selection.color().g, expected.g);
    EXPECT_EQ(selection.color().b, expected.b);
    EXPECT_EQ(selection.color().a, expected.a);
}

TEST(TextSelection, DrawPaintsOneRectPerRange) {
    TextSelection selection;
    selection.setRange(TextRange(0, 3));

    BLImage image(20, 20, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.clear_all();
    selection.draw(ctx, std::vector<newui::Rect>{newui::Rect(2.0f, 2.0f, 10.0f, 10.0f)});
    ctx.end();

    EXPECT_GT(AlphaAt(image, 5, 5), 0);
    EXPECT_EQ(AlphaAt(image, 15, 15), 0);
}

TEST(TextSelection, DrawPaintsNothingForAZeroWidthRect) {
    // draw() no longer inspects ranges_ at all - it just paints every
    // rect it's given (see its own doc comment: index-pairing against
    // ranges_ silently dropped every rect past the first for a
    // multi-line-wrapped selection, a real bug). A genuinely empty range
    // never produces a rect with real area in the first place -
    // TextLayoutEngine::hitTestRange() returns a zero-width rect for one,
    // not an omitted entry (see its own regression test) - so a
    // zero-width rect here is what a real caller would actually pass,
    // not a fabricated non-zero one the old version of this test used.
    TextSelection selection;
    selection.setRange(TextRange(3, 0));  // an empty (caret-like) range

    BLImage image(20, 20, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.clear_all();
    selection.draw(ctx, std::vector<newui::Rect>{newui::Rect(2.0f, 2.0f, 0.0f, 10.0f)});
    ctx.end();

    EXPECT_EQ(AlphaAt(image, 5, 5), 0);
}

TEST(TextSelection, DrawIgnoresRangesWithNoMatchingRect) {
    TextSelection selection;
    selection.addRange(TextRange(0, 3));
    selection.addRange(TextRange(5, 2));

    BLImage image(20, 20, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.clear_all();
    // Only one rect for two ranges - draw() should paint just the first
    // and stop, not read past rects' own end.
    selection.draw(ctx, std::vector<newui::Rect>{newui::Rect(2.0f, 2.0f, 4.0f, 4.0f)});
    ctx.end();

    EXPECT_GT(AlphaAt(image, 3, 3), 0);
}

TEST(TextModel, DefaultConstructedIsEmpty) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>();
    EXPECT_TRUE(model.empty());
    EXPECT_EQ(model.length(), 0u);
    EXPECT_EQ(model.text(), u"");
}

TEST(TextModel, ConstructedFromStringHoldsItDirectly) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    EXPECT_FALSE(model.empty());
    EXPECT_EQ(model.length(), 5u);
    EXPECT_EQ(model.text(), u"hello");
}

TEST(TextModel, StorageReflectsCurrentContent) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    EXPECT_EQ(model.storage().text(), u"hello");
}

TEST(TextModel, SetTextReplacesContentAndFiresOnChanged) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    int onChangedCount = 0;
    model.onChanged.add([&](newui::Model&) {
        ++onChangedCount;
        return newui::SyncReturn::Handled;
        });

    model.setText(u"goodbye");

    EXPECT_EQ(model.text(), u"goodbye");
    EXPECT_EQ(onChangedCount, 1);
}

TEST(TextModel, InsertUpdatesTextAndFiresOnChanged) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hlo");
    int onChangedCount = 0;
    model.onChanged.add([&](newui::Model&) {
        ++onChangedCount;
        return newui::SyncReturn::Handled;
        });

    model.insert(1, u"el");

    EXPECT_EQ(model.text(), u"hello");
    EXPECT_EQ(onChangedCount, 1);
}

TEST(TextModel, RemoveUpdatesTextAndFiresOnChanged) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello world");
    int onChangedCount = 0;
    model.onChanged.add([&](newui::Model&) {
        ++onChangedCount;
        return newui::SyncReturn::Handled;
        });

    model.remove(TextRange(5, 6));

    EXPECT_EQ(model.text(), u"hello");
    EXPECT_EQ(onChangedCount, 1);
}

TEST(TextModel, ReplaceUpdatesTextAndFiresOnChanged) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello world");
    int onChangedCount = 0;
    model.onChanged.add([&](newui::Model&) {
        ++onChangedCount;
        return newui::SyncReturn::Handled;
        });

    model.replace(TextRange(6, 5), u"there");

    EXPECT_EQ(model.text(), u"hello there");
    EXPECT_EQ(onChangedCount, 1);
}

TEST(TextModel, ClearEmptiesContentAndFiresOnClearedAndOnChanged) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    int onClearedCount = 0;
    int onChangedCount = 0;
    model.onCleared.add([&](newui::Model&) {
        ++onClearedCount;
        return newui::SyncReturn::Handled;
        });
    model.onChanged.add([&](newui::Model&) {
        ++onChangedCount;
        return newui::SyncReturn::Handled;
        });

    model.clear();

    EXPECT_TRUE(model.empty());
    EXPECT_EQ(onClearedCount, 1);
    EXPECT_EQ(onChangedCount, 1);
}

TEST(TextModel, ValueReturnsCurrentTextBoxedAsWstring) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    std::any result = model.value();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::any_cast<std::u16string>(result), u"hello");
}

TEST(TextModel, SetValueWithWstringReplacesTextAndFiresOnChanged) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    int onChangedCount = 0;
    model.onChanged.add([&](newui::Model&) {
        ++onChangedCount;
        return newui::SyncReturn::Handled;
        });

    model.setValue(std::any(std::u16string(u"goodbye")));

    EXPECT_EQ(model.text(), u"goodbye");
    EXPECT_EQ(onChangedCount, 1);
}

TEST(TextModel, SetValueWithWrongTypeIsANoOp) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    model.setValue(std::any(std::string("goodbye")));  // not a wstring
    EXPECT_EQ(model.text(), u"hello");
}

TEST(TextModel, AddViewThenMutatingDoesNotCrashAndARemovedViewIsLeftAlone) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    auto* view = new newui::SubView();
    model.addView(view);
    EXPECT_EQ(model.viewCount(), 1u);

    // Exercises updateAllViews() against a real registered View.
    model.setText(u"goodbye");

    model.removeView(view);   // whoever registered it removes it before it goes
    view->destroy();
    delete view;
    EXPECT_EQ(model.viewCount(), 0u);

    model.setText(u"final");
    EXPECT_EQ(model.text(), u"final");
}

TEST(TextSelection, BeforeAndAfterSelectionChangedFireOnSetRangeWithTheNewRange) {
    TextSelection selection;
    TextRange seenBefore, seenAfter;
    int beforeCount = 0, afterCount = 0;
    selection.onBeforeSelectionChanged.add([&](TextSelection&, const TextRange& range, bool&) {
        ++beforeCount;
        seenBefore = range;
        return newui::SyncReturn::Handled;
        });
    selection.onAfterSelectionChanged.add([&](TextSelection&, const TextRange& range) {
        ++afterCount;
        seenAfter = range;
        return newui::SyncReturn::Handled;
        });

    selection.setRange(TextRange(3, 5));

    EXPECT_EQ(beforeCount, 1);
    EXPECT_EQ(afterCount, 1);
    EXPECT_EQ(seenBefore, TextRange(3, 5));
    EXPECT_EQ(seenAfter, TextRange(3, 5));
    ASSERT_EQ(selection.ranges().size(), 1u);
    EXPECT_EQ(selection.ranges()[0], TextRange(3, 5));
}

TEST(TextSelection, VetoingBeforeSelectionChangedPreventsSetRange) {
    TextSelection selection;
    selection.setRange(TextRange(0, 2));
    selection.onBeforeSelectionChanged.add([](TextSelection&, const TextRange&, bool& canChange) {
        canChange = false;
        return newui::SyncReturn::Handled;
        });
    int afterCount = 0;
    selection.onAfterSelectionChanged.add([&](TextSelection&, const TextRange&) {
        ++afterCount;
        return newui::SyncReturn::Handled;
        });

    selection.setRange(TextRange(3, 5));

    EXPECT_EQ(afterCount, 0);
    ASSERT_EQ(selection.ranges().size(), 1u);
    EXPECT_EQ(selection.ranges()[0], TextRange(0, 2));  // unchanged
}

TEST(TextSelection, BeforeAndAfterSelectionChangedFireOnAddRangeWithTheAddedRange) {
    TextSelection selection;
    selection.setRange(TextRange(0, 2));
    TextRange seen;
    selection.onAfterSelectionChanged.add([&](TextSelection&, const TextRange& range) {
        seen = range;
        return newui::SyncReturn::Handled;
        });

    selection.addRange(TextRange(10, 3));

    EXPECT_EQ(seen, TextRange(10, 3));
    ASSERT_EQ(selection.ranges().size(), 2u);
}

TEST(TextSelection, BeforeAndAfterSelectionChangedFireOnClearWithAnInvalidRange) {
    TextSelection selection;
    selection.setRange(TextRange(0, 2));
    TextRange seen(99, 99);  // deliberately not default, to prove clear()'s range actually overwrites it
    selection.onAfterSelectionChanged.add([&](TextSelection&, const TextRange& range) {
        seen = range;
        return newui::SyncReturn::Handled;
        });

    selection.clear();

    EXPECT_FALSE(seen.isValid());
    EXPECT_TRUE(selection.isEmpty());
}

TEST(TextSelection, VetoingBeforeSelectionChangedPreventsClear) {
    TextSelection selection;
    selection.setRange(TextRange(0, 2));
    selection.onBeforeSelectionChanged.add([](TextSelection&, const TextRange&, bool& canChange) {
        canChange = false;
        return newui::SyncReturn::Handled;
        });

    selection.clear();

    EXPECT_FALSE(selection.isEmpty());
}

namespace {

// Bundles every counter a TextModel event test needs - avoids seven
// TEST bodies each hand-declaring the same five counters/subscriptions.
struct TextModelEventCounters {
    int beforeChar = 0, afterChar = 0;
    int beforeRangeChanged = 0, afterRangeChanged = 0;
    int onChanged = 0;
    size_t lastCharOffset = 0;
    char16_t lastChar = 0;
    CharChangeKind lastCharKind = CharChangeKind::Inserted;
    TextRange lastRange;
    std::u16string lastReplacement;

    explicit TextModelEventCounters(TextModel& model) {
        model.onBeforeChar.add([this](TextModel&, size_t offset, char16_t ch, CharChangeKind kind, bool&) {
            ++beforeChar;
            lastCharOffset = offset;
            lastChar = ch;
            lastCharKind = kind;
            return newui::SyncReturn::Handled;
            });
        model.onAfterChar.add([this](TextModel&, size_t, char16_t, CharChangeKind) {
            ++afterChar;
            return newui::SyncReturn::Handled;
            });
        model.onBeforeRangeChanged.add([this](TextModel&, const TextRange& range, const std::u16string& replacement, bool&) {
            ++beforeRangeChanged;
            lastRange = range;
            lastReplacement = replacement;
            return newui::SyncReturn::Handled;
            });
        model.onAfterRangeChanged.add([this](TextModel&, const TextRange&, const std::u16string&) {
            ++afterRangeChanged;
            return newui::SyncReturn::Handled;
            });
        model.onChanged.add([this](newui::Model&) {
            ++onChanged;
            return newui::SyncReturn::Handled;
            });
    }
};

}  // namespace

TEST(TextModel, SingleCharacterInsertFiresOnlyCharEvents) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hllo");
    TextModelEventCounters counters(model);

    model.insert(1, u"e");

    EXPECT_EQ(model.text(), u"hello");
    EXPECT_EQ(counters.beforeChar, 1);
    EXPECT_EQ(counters.afterChar, 1);
    EXPECT_EQ(counters.beforeRangeChanged, 0);
    EXPECT_EQ(counters.afterRangeChanged, 0);
    EXPECT_EQ(counters.onChanged, 1);
    EXPECT_EQ(counters.lastCharOffset, 1u);
    EXPECT_EQ(counters.lastChar, u'e');
    EXPECT_EQ(counters.lastCharKind, CharChangeKind::Inserted);
}

TEST(TextModel, MultiCharacterInsertFiresOnlyRangeChangedEvents) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hlo");
    TextModelEventCounters counters(model);

    model.insert(1, u"el");

    EXPECT_EQ(model.text(), u"hello");
    EXPECT_EQ(counters.beforeChar, 0);
    EXPECT_EQ(counters.afterChar, 0);
    EXPECT_EQ(counters.beforeRangeChanged, 1);
    EXPECT_EQ(counters.afterRangeChanged, 1);
    EXPECT_EQ(counters.lastRange, TextRange(1, 0));
    EXPECT_EQ(counters.lastReplacement, u"el");
}

TEST(TextModel, SingleCharacterRemoveFiresOnlyCharEventsWithTheRemovedCharacter) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    TextModelEventCounters counters(model);

    model.remove(TextRange(1, 1));  // removes 'e'

    EXPECT_EQ(model.text(), u"hllo");
    EXPECT_EQ(counters.beforeChar, 1);
    EXPECT_EQ(counters.afterChar, 1);
    EXPECT_EQ(counters.beforeRangeChanged, 0);
    EXPECT_EQ(counters.afterRangeChanged, 0);
    EXPECT_EQ(counters.lastCharOffset, 1u);
    EXPECT_EQ(counters.lastChar, u'e');
    EXPECT_EQ(counters.lastCharKind, CharChangeKind::Removed);
}

TEST(TextModel, MultiCharacterRemoveFiresOnlyRangeChangedEvents) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello world");
    TextModelEventCounters counters(model);

    model.remove(TextRange(5, 6));

    EXPECT_EQ(model.text(), u"hello");
    EXPECT_EQ(counters.beforeChar, 0);
    EXPECT_EQ(counters.afterChar, 0);
    EXPECT_EQ(counters.beforeRangeChanged, 1);
    EXPECT_EQ(counters.afterRangeChanged, 1);
    EXPECT_EQ(counters.lastRange, TextRange(5, 6));
    EXPECT_EQ(counters.lastReplacement, u"");
}

TEST(TextModel, ReplaceAlwaysFiresRangeChangedEvenAtSingleCharacterLength) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hxllo");
    TextModelEventCounters counters(model);

    // A 1-for-1 replace isn't treated as a Char event - see TextModel's
    // own class comment on why replace() always goes through
    // RangeChanged regardless of length.
    model.replace(TextRange(1, 1), u"e");

    EXPECT_EQ(model.text(), u"hello");
    EXPECT_EQ(counters.beforeChar, 0);
    EXPECT_EQ(counters.afterChar, 0);
    EXPECT_EQ(counters.beforeRangeChanged, 1);
    EXPECT_EQ(counters.afterRangeChanged, 1);
    EXPECT_EQ(counters.lastRange, TextRange(1, 1));
    EXPECT_EQ(counters.lastReplacement, u"e");
}

TEST(TextModel, SetTextFiresRangeChangedWithTheFullOldRangeAndNewText) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    TextModelEventCounters counters(model);

    model.setText(u"goodbye");

    EXPECT_EQ(counters.beforeChar, 0);
    EXPECT_EQ(counters.beforeRangeChanged, 1);
    EXPECT_EQ(counters.lastRange, TextRange(0, 5));  // "hello"'s own length
    EXPECT_EQ(counters.lastReplacement, u"goodbye");
}

TEST(TextModel, ClearFiresRangeChangedWithTheFullOldRange) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    TextModelEventCounters counters(model);
    int onClearedCount = 0;
    model.onCleared.add([&](newui::Model&) {
        ++onClearedCount;
        return newui::SyncReturn::Handled;
        });

    model.clear();

    EXPECT_EQ(counters.beforeRangeChanged, 1);
    EXPECT_EQ(counters.afterRangeChanged, 1);
    EXPECT_EQ(counters.lastRange, TextRange(0, 5));
    EXPECT_EQ(counters.lastReplacement, u"");
    EXPECT_EQ(onClearedCount, 1);
}

TEST(TextModel, VetoingBeforeCharPreventsInsertAndSuppressesEverythingAfter) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hllo");
    model.onBeforeChar.add([](TextModel&, size_t, char16_t, CharChangeKind, bool& canChange) {
        canChange = false;
        return newui::SyncReturn::Handled;
        });
    TextModelEventCounters counters(model);

    model.insert(1, u"e");

    EXPECT_EQ(model.text(), u"hllo");  // unchanged
    EXPECT_EQ(counters.afterChar, 0);
    EXPECT_EQ(counters.onChanged, 0);
}

TEST(TextModel, VetoingBeforeRangeChangedPreventsReplaceAndSuppressesEverythingAfter) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello world");
    model.onBeforeRangeChanged.add([](TextModel&, const TextRange&, const std::u16string&, bool& canChange) {
        canChange = false;
        return newui::SyncReturn::Handled;
        });
    TextModelEventCounters counters(model);

    model.replace(TextRange(6, 5), u"there");

    EXPECT_EQ(model.text(), u"hello world");  // unchanged
    EXPECT_EQ(counters.afterRangeChanged, 0);
    EXPECT_EQ(counters.onChanged, 0);
}

TEST(TextModel, VetoingBeforeRangeChangedPreventsClearAndOnClearedDoesNotFire) {
    TestOwner owner;
    auto& model = *owner.make<TextModel>(u"hello");
    model.onBeforeRangeChanged.add([](TextModel&, const TextRange&, const std::u16string&, bool& canChange) {
        canChange = false;
        return newui::SyncReturn::Handled;
        });
    int onClearedCount = 0;
    model.onCleared.add([&](newui::Model&) {
        ++onClearedCount;
        return newui::SyncReturn::Handled;
        });

    model.clear();

    EXPECT_EQ(model.text(), u"hello");  // unchanged
    EXPECT_EQ(onClearedCount, 0);
}

TEST(DirectWriteResources, FactoriesAreLiveAndUsable) {
    ID2D1Factory& d2d = DirectWriteResources::d2dFactory();
    FLOAT dpiX = 0.0f, dpiY = 0.0f;
    d2d.GetDesktopDpi(&dpiX, &dpiY);
    EXPECT_GT(dpiX, 0.0f);

    IDWriteFactory& dwrite = DirectWriteResources::dwriteFactory();
    IDWriteTextFormat* format = nullptr;
    HRESULT hr = dwrite.CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", &format);
    EXPECT_TRUE(SUCCEEDED(hr));
    if (format != nullptr) {
        format->Release();
    }
}

TEST(DirectWriteResources, RepeatedCallsReturnTheSameSingletonInstance) {
    // Same Meyer's-singleton contract FontManager::instance() etc.
    // already have - two calls resolve to the same live object, not two
    // independently-created factories.
    EXPECT_EQ(&DirectWriteResources::d2dFactory(), &DirectWriteResources::d2dFactory());
    EXPECT_EQ(&DirectWriteResources::dwriteFactory(), &DirectWriteResources::dwriteFactory());
}

TEST(TextRenderer, RenderWithNonPositiveSizeIsANoOp) {
    TextRenderer renderer;
    BLImage image(10, 10, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.clear_all();

    newui::Font font;
    newui::Color black(0.0f, 0.0f, 0.0f, 1.0f);
    renderer.render(ctx, 0, 10, u"hello", font, black);   // width <= 0
    renderer.render(ctx, 10, 0, u"hello", font, black);   // height <= 0
    ctx.end();

    BLImageData data;
    image.get_data(&data);
    const uint8_t* base = static_cast<const uint8_t*>(data.pixel_data);
    const uint32_t* row = reinterpret_cast<const uint32_t*>(base);
    EXPECT_EQ(row[0] >> 24, 0u);
}

TEST(TextRenderer, RenderDrawsVisiblePixelsForNonEmptyText) {
    TextRenderer renderer;
    BLImage image(120, 40, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.clear_all();

    newui::Font font;
    font.setSize(16.0f);
    newui::Color black(0.0f, 0.0f, 0.0f, 1.0f);
    renderer.render(ctx, 120, 40, u"Hi", font, black);
    ctx.end();

    BLImageData data;
    image.get_data(&data);
    const uint8_t* base = static_cast<const uint8_t*>(data.pixel_data);
    bool sawInk = false;
    for (int y = 0; y < 40 && !sawInk; ++y) {
        const uint32_t* row = reinterpret_cast<const uint32_t*>(base + y * data.stride);
        for (int x = 0; x < 120; ++x) {
            if ((row[x] >> 24) > 0) {
                sawInk = true;
                break;
            }
        }
    }
    EXPECT_TRUE(sawInk);
}

TEST(TextRenderer, RenderIsSafeAcrossRepeatedCallsWithTheSameFont) {
    // The very first render() on a fresh TextRenderer has to (re)create
    // its cached IDWriteTextFormat from scratch (starts null) - a second
    // render() with the exact same Font exercises ensureTextFormat()'s
    // cache-hit path instead. Neither is directly observable from outside,
    // but both have to run without crashing/misbehaving.
    TextRenderer renderer;
    BLImage image(120, 40, BL_FORMAT_PRGB32);
    BLContext ctx(image);

    newui::Font font;
    newui::Color black(0.0f, 0.0f, 0.0f, 1.0f);

    renderer.render(ctx, 120, 40, u"one", font, black);
    renderer.render(ctx, 120, 40, u"two", font, black);
    ctx.end();

    SUCCEED();
}

TEST(TextRenderer, RenderIsSafeAcrossRepeatedCallsWithADifferentFont) {
    // Exercises ensureTextFormat()'s cache-miss/recreate path - the
    // second call's Font differs (size), forcing the cached
    // IDWriteTextFormat to be dropped and rebuilt.
    TextRenderer renderer;
    BLImage image(120, 40, BL_FORMAT_PRGB32);
    BLContext ctx(image);

    newui::Font smallFont;
    smallFont.setSize(10.0f);
    newui::Font bigFont;
    bigFont.setSize(20.0f);
    newui::Color black(0.0f, 0.0f, 0.0f, 1.0f);

    renderer.render(ctx, 120, 40, u"one", smallFont, black);
    renderer.render(ctx, 120, 40, u"two", bigFont, black);
    ctx.end();

    SUCCEED();
}

TEST(TextLayoutEngine, HitTestMethodsReturnNothingBeforeAnySuccessfulUpdate) {
    TextLayoutEngine engine;

    EXPECT_TRUE(engine.hitTestRange(TextRange(0, 5)).empty());

    newui::Point topLeft(99.0f, 99.0f);
    float height = 99.0f;
    engine.hitTestPosition(TextPosition(0), topLeft, height);
    EXPECT_EQ(topLeft, newui::Point());
    EXPECT_EQ(height, 0.0f);

    EXPECT_FALSE(engine.hitTestPoint(newui::Point(5.0f, 5.0f)).isValid());
}

TEST(TextLayoutEngine, UpdateWithValidInputsSucceeds) {
    TextLayoutEngine engine;
    TextStorage storage(u"Hello World");
    newui::Font font;

    EXPECT_TRUE(engine.update(storage, font, 500.0f, 200.0f));
}

TEST(TextLayoutEngine, HitTestPositionReturnsAPositiveHeightForAValidPosition) {
    TextLayoutEngine engine;
    TextStorage storage(u"Hello World");
    newui::Font font;
    font.setSize(16.0f);
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));

    newui::Point topLeft;
    float height = 0.0f;
    engine.hitTestPosition(TextPosition(0), topLeft, height);

    EXPECT_GT(height, 0.0f);
    EXPECT_NEAR(topLeft.x, 0.0f, 0.5f);
    EXPECT_NEAR(topLeft.y, 0.0f, 0.5f);
}

TEST(TextLayoutEngine, HitTestPositionLeavesOutputsAtDefaultForAnInvalidPosition) {
    TextLayoutEngine engine;
    TextStorage storage(u"Hello World");
    newui::Font font;
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));

    newui::Point topLeft(99.0f, 99.0f);
    float height = 99.0f;
    engine.hitTestPosition(TextPosition(), topLeft, height);  // default = invalid

    EXPECT_EQ(topLeft, newui::Point());
    EXPECT_EQ(height, 0.0f);
}

TEST(TextLayoutEngine, HitTestRangeReturnsOneRectForARangeThatFitsOnASingleLine) {
    TextLayoutEngine engine;
    TextStorage storage(u"Hello World");
    newui::Font font;
    font.setSize(16.0f);
    // Wide/tall enough that "Hello World" needs no wrapping at all.
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));

    std::vector<newui::Rect> rects = engine.hitTestRange(TextRange(0, 5));  // "Hello"

    ASSERT_EQ(rects.size(), 1u);
    EXPECT_GT(rects[0].width(), 0.0f);
    EXPECT_GT(rects[0].height(), 0.0f);
}

TEST(TextLayoutEngine, HitTestRangeReturnsMultipleRectsForARangeSpanningWrappedLines) {
    TextLayoutEngine engine;
    // A long run of distinct words with a narrow maxWidth forces DirectWrite
    // to wrap across several lines - the whole-text range then has to span
    // more than one of those lines.
    TextStorage storage(u"AAAA BBBB CCCC DDDD EEEE FFFF");
    newui::Font font;
    font.setSize(20.0f);
    ASSERT_TRUE(engine.update(storage, font, 60.0f, 500.0f));

    std::vector<newui::Rect> rects = engine.hitTestRange(TextRange(0, storage.length()));

    EXPECT_GT(rects.size(), 1u);
}

TEST(TextLayoutEngine, WordWrapFalseStaysOnOneLineAtTheSameNarrowWidthThatWouldOtherwiseWrap) {
    // Same text/width/font as HitTestRangeReturnsMultipleRectsForARangeSpanningWrappedLines
    // above - wordWrap=true wraps it across several lines there; this
    // confirms wordWrap=false (TextField's own single-line case,
    // controls.cpp) genuinely suppresses that instead of merely "not
    // needing" to wrap for short-enough text - see TextController::
    // ensureLayoutUpToDate()'s own doc comment (controls.h).
    TextLayoutEngine engine;
    TextStorage storage(u"AAAA BBBB CCCC DDDD EEEE FFFF");
    newui::Font font;
    font.setSize(20.0f);
    ASSERT_TRUE(engine.update(storage, font, 60.0f, 500.0f, /*wordWrap=*/false));

    std::vector<newui::Rect> rects = engine.hitTestRange(TextRange(0, storage.length()));

    EXPECT_EQ(rects.size(), 1u);
}

TEST(TextLayoutEngine, HitTestRangeOfAnOutOfBoundsRangeDoesNotCrash) {
    // DirectWrite doesn't report "nothing" for a range entirely past the
    // end of the text - it reports a degenerate (zero-width) region at
    // the end-of-text position instead. This only asserts that calling
    // it with an out-of-bounds range is safe (no crash/exception) and
    // doesn't fabricate real (non-zero-width) selection geometry out of
    // nowhere - not that the result is empty.
    TextLayoutEngine engine;
    TextStorage storage(u"Hello");
    newui::Font font;
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));

    std::vector<newui::Rect> rects = engine.hitTestRange(TextRange(1000, 5));

    for (const newui::Rect& rect : rects) {
        EXPECT_FLOAT_EQ(rect.width(), 0.0f);
    }
}

TEST(TextLayoutEngine, HitTestPointReturnsAPositionNearTheStartForAPointNearTheOrigin) {
    TextLayoutEngine engine;
    TextStorage storage(u"Hello World");
    newui::Font font;
    font.setSize(16.0f);
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));

    TextPosition position = engine.hitTestPoint(newui::Point(1.0f, 5.0f));

    ASSERT_TRUE(position.isValid());
    EXPECT_LE(position.offset(), storage.length());
}

TEST(TextLayoutEngine, UpdateReflectsChangedTextOnASubsequentCall) {
    TextLayoutEngine engine;
    newui::Font font;
    font.setSize(16.0f);

    TextStorage shortStorage(u"Hi");
    ASSERT_TRUE(engine.update(shortStorage, font, 500.0f, 200.0f));
    std::vector<newui::Rect> shortRects = engine.hitTestRange(TextRange(0, shortStorage.length()));
    ASSERT_EQ(shortRects.size(), 1u);

    TextStorage longerStorage(u"Hello World, this is a longer line of text");
    ASSERT_TRUE(engine.update(longerStorage, font, 500.0f, 200.0f));
    std::vector<newui::Rect> longerRects = engine.hitTestRange(TextRange(0, longerStorage.length()));

    ASSERT_EQ(longerRects.size(), 1u);
    // A longer string laid out on the same single line should measure
    // wider - proves update() actually rebuilt against the new text
    // rather than reusing the first call's cached layout.
    EXPECT_GT(longerRects[0].width(), shortRects[0].width());
}

namespace {
    bool imageHasInk(const BLImage& image) {
        BLImageData data;
        image.get_data(&data);
        const uint8_t* base = static_cast<const uint8_t*>(data.pixel_data);
        for (int y = 0; y < data.size.h; ++y) {
            const uint32_t* row = reinterpret_cast<const uint32_t*>(base + y * data.stride);
            for (int x = 0; x < data.size.w; ++x) {
                if ((row[x] >> 24) > 0) {
                    return true;
                }
            }
        }
        return false;
    }
}

TEST(TextLayoutEngine, SplitsTheTextIntoLinesAtEachBreak) {
    TextLayoutEngine engine;
    newui::Font font;
    TextStorage storage(u"a\nbb\r\nccc");
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));

    ASSERT_EQ(engine.lineCount(), 3u);
    EXPECT_EQ(engine.lineStart(0), 0u);
    EXPECT_EQ(engine.lineLength(0), 1u);
    EXPECT_EQ(engine.lineStart(1), 2u);
    EXPECT_EQ(engine.lineLength(1), 2u);
    EXPECT_EQ(engine.lineStart(2), 6u);
    EXPECT_EQ(engine.lineLength(2), 3u);
    EXPECT_EQ(engine.lineAt(4), 1u);
    EXPECT_EQ(engine.lineAt(9), 2u);
    EXPECT_GT(engine.lineTop(1), engine.lineTop(0));
    EXPECT_FLOAT_EQ(engine.lineTop(2), engine.lineTop(1) + engine.lineHeight(1));
    EXPECT_FLOAT_EQ(engine.contentHeight(), engine.lineTop(2) + engine.lineHeight(2));
}

// Run with --gtest_also_run_disabled_tests to see the numbers.
TEST(TextLayoutEngine, DISABLED_TimingsOnALargeText) {
    using clock = std::chrono::steady_clock;
    auto ms = [](clock::time_point a, clock::time_point b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    std::u16string text;
    for (int i = 0; i < 100000; ++i) {
        text += u"    int value" + newui::utf8ToUtf16(std::to_string(i)) + u" = compute(alpha, beta);\n";
    }
    TextStorage storage(text);
    TextLayoutEngine engine;
    newui::Font font;
    auto t0 = clock::now();
    ASSERT_TRUE(engine.update(storage, font, 800.0f, 600.0f, false));
    auto t1 = clock::now();
    // A keystroke in the middle.
    storage.insert(text.size() / 2, u"x");
    ASSERT_TRUE(engine.update(storage, font, 800.0f, 600.0f, false));
    auto t2 = clock::now();
    storage.insert(text.size() / 2 + 1, u"y");
    ASSERT_TRUE(engine.update(storage, font, 800.0f, 600.0f, false));
    auto t3 = clock::now();
    std::printf("100000 lines: first full layout %.0f ms (%zu DirectWrite layouts), keystroke %.2f ms then %.2f ms (%zu built)\n",
        ms(t0, t1), static_cast<std::size_t>(engine.lineCount()), ms(t1, t2), ms(t2, t3), engine.layoutsBuiltLastUpdate());
}

TEST(TextLayoutEngine, ALoneCrBreaksALineToo) {
    TextLayoutEngine engine;
    newui::Font font;
    TextStorage storage(u"a\rbb\r\nccc\rd");
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));

    ASSERT_EQ(engine.lineCount(), 4u);
    EXPECT_EQ(engine.lineStart(1), 2u);
    EXPECT_EQ(engine.lineLength(1), 2u);
    EXPECT_EQ(engine.lineStart(2), 6u);
    EXPECT_EQ(engine.lineLength(2), 3u);
    EXPECT_EQ(engine.lineStart(3), 10u);
    EXPECT_EQ(engine.lineLength(3), 1u);
}

namespace {
    // The edit-aware update against a from-scratch one on the same final text.
    void expectSameLines(const TextLayoutEngine& a, const TextLayoutEngine& b) {
        ASSERT_EQ(a.lineCount(), b.lineCount());
        for (std::size_t i = 0; i < a.lineCount(); ++i) {
            EXPECT_EQ(a.lineStart(i), b.lineStart(i)) << "line " << i;
            EXPECT_EQ(a.lineLength(i), b.lineLength(i)) << "line " << i;
        }
    }
}

TEST(TextLayoutEngine, EditsThatMakeOrBreakACrLfPairMatchAFreshLayout) {
    struct Case { const char16_t* before; std::size_t at; std::size_t remove; const char16_t* insert; };
    const Case cases[] = {
        { u"a\rb\nc", 2, 0, u"\n" },       // '\n' typed after a '\r': "\r\n"
        { u"a\r\nb\nc", 2, 1, u"" },       // its '\n' deleted: a lone '\r' again
        { u"a\r\nb\nc", 1, 1, u"" },       // its '\r' deleted
        { u"a\nb\nc", 1, 0, u"\r" },       // '\r' typed before a '\n'
        { u"a\nb\nc", 1, 0, u"x\r" },      // text ending in '\r' typed before a '\n'
        { u"a\rb\rc", 2, 0, u"\n\r" },
        { u"a\r\rb", 2, 0, u"\n" },        // between two lone '\r's
        { u"one\r\ntwo\r\nthree", 5, 3, u"" },   // a whole line removed
    };
    for (const Case& c : cases) {
        TextLayoutEngine incremental;
        newui::Font font;
        TextStorage storage(c.before);
        ASSERT_TRUE(incremental.update(storage, font, 500.0f, 200.0f));
        storage.replace(TextRange(c.at, c.remove), c.insert);
        ASSERT_TRUE(incremental.update(storage, font, 500.0f, 200.0f));

        TextLayoutEngine fresh;
        ASSERT_TRUE(fresh.update(storage, font, 500.0f, 200.0f));
        expectSameLines(incremental, fresh);
    }
}

TEST(TextLayoutEngine, EmptyAndTrailingLinesHaveARealHeight) {
    TextLayoutEngine engine;
    newui::Font font;
    TextStorage storage(u"abc\n");
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));

    ASSERT_EQ(engine.lineCount(), 2u);
    EXPECT_NEAR(engine.lineHeight(1), engine.lineHeight(0), 0.5f);

    newui::Point topLeft;
    float height = 0.0f;
    engine.hitTestPosition(TextPosition(4), topLeft, height);
    EXPECT_NEAR(topLeft.y, engine.lineTop(1), 0.5f);
    EXPECT_GT(height, 0.0f);
}

TEST(TextLayoutEngine, AnEditRebuildsOnlyTheLinesItTouched) {
    TextLayoutEngine engine;
    newui::Font font;
    TextStorage original(u"one\ntwo\nthree\nfour\nfive");
    ASSERT_TRUE(engine.update(original, font, 500.0f, 200.0f));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 5u);

    TextStorage edited(u"one\ntwo\nthreeX\nfour\nfive");
    ASSERT_TRUE(engine.update(edited, font, 500.0f, 200.0f));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 1u);

    TextStorage split(u"one\ntwo\nthr\neeX\nfour\nfive");
    ASSERT_TRUE(engine.update(split, font, 500.0f, 200.0f));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 2u);
    EXPECT_EQ(engine.lineCount(), 6u);
    EXPECT_EQ(engine.lineStart(5), 21u);

    // A different width re-lays out everything.
    ASSERT_TRUE(engine.update(split, font, 400.0f, 200.0f));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 6u);
}

TEST(TextLayoutEngine, AResizeKeepsTheLayoutsWhenTheTextDoesNotWrap) {
    TextLayoutEngine engine;
    newui::Font font;
    TextStorage storage(u"one\ntwo\nthree\nfour\nfive");
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 5u);

    // Dragging a splitter changes the area every few milliseconds: nothing is laid out again.
    ASSERT_TRUE(engine.update(storage, font, 400.0f, 150.0f, false));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 0u);
    EXPECT_EQ(engine.lineCount(), 5u);

    // Wrapping on does depend on the width.
    ASSERT_TRUE(engine.update(storage, font, 400.0f, 150.0f, true));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 5u);
}

// Only the lines asked about lately have a DirectWrite layout (about 2 KB each): the others' are made again, the same.
TEST(TextLayoutEngine, ALineLongOutOfViewAnswersAsWhenItWasLaidOutAlone) {
    const newui::Font font;
    std::u16string text;
    std::vector<std::u16string> texts;
    std::vector<TextFontRun> runs;
    for (std::size_t i = 0; i < 1500; ++i) {   // more than are kept
        texts.push_back(std::u16string(1 + i % 7, u'w') + u"\ti" + std::u16string(i % 90, u'm') + u" end");
        TextFontRun bold;
        bold.start = text.size() + 1;
        bold.length = i % 5;
        bold.bold = true;
        runs.push_back(bold);
        text += texts.back() + u"\n";
    }
    const TextStorage storage(text);
    TextLayoutEngine engine;
    ASSERT_TRUE(engine.update(storage, font, 300.0f, 200.0f, true, runs));
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t i = 0; i < texts.size(); i += 1 + pass) {
            SCOPED_TRACE("pass " + std::to_string(pass) + " line " + std::to_string(i));
            const TextStorage one(texts[i]);
            TextFontRun bold = runs[i];
            bold.start = 1;
            TextLayoutEngine alone;
            ASSERT_TRUE(alone.update(one, font, 300.0f, 200.0f, true, { bold }));
            ASSERT_FLOAT_EQ(engine.lineHeight(i), alone.lineHeight(0));
            const std::size_t start = engine.lineStart(i);
            const std::size_t at = texts[i].size() - 2;
            newui::Point expected;
            newui::Point got;
            float expectedHeight = 0.0f;
            float gotHeight = 0.0f;
            alone.hitTestPosition(TextPosition(at), expected, expectedHeight);
            engine.hitTestPosition(TextPosition(start + at), got, gotHeight);
            ASSERT_FLOAT_EQ(got.x, expected.x);
            ASSERT_NEAR(got.y - engine.lineTop(i), expected.y, 0.05f);
            ASSERT_FLOAT_EQ(gotHeight, expectedHeight);
            ASSERT_EQ(engine.hitTestPoint(newui::Point(got.x + 0.5f, got.y + 2.0f)).offset(), start + at);
            ASSERT_EQ(engine.lineRange(TextPosition(start + at)).start(), start + alone.lineRange(TextPosition(at)).start());
            ASSERT_EQ(engine.nextCluster(storage, start + at), start + at + 1);
            ASSERT_EQ(engine.previousCluster(storage, start + at), start + at - 1);
        }
    }
}

TEST(TextLayoutEngine, ALargeTextsLinesTakeLittleMemory) {
    constexpr std::size_t kLines = 60000;
    std::u16string text;
    for (std::size_t i = 0; i < kLines; ++i) {
        text += u"    value_ += each;\n";
    }
    const TextStorage storage(text);
    const newui::Font font;
    TextLayoutEngine engine;
    const auto inUse = []() {
        PROCESS_MEMORY_COUNTERS_EX use{};
        ::GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&use), sizeof(use));
        return use.PrivateUsage;
    };
    const std::size_t before = inUse();
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false));
    const std::size_t after = inUse();
    EXPECT_LT(after > before ? (after - before) / kLines : 0, 1500u) << "bytes a line";   // over 2 KB with a layout for each; Debug adds hundreds
}

TEST(TextLayoutEngine, HitTestingMapsAcrossLines) {
    TextLayoutEngine engine;
    newui::Font font;
    font.setSize(16.0f);
    TextStorage storage(u"first\nsecond\nthird");
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));

    newui::Point topLeft;
    float height = 0.0f;
    engine.hitTestPosition(TextPosition(8), topLeft, height);
    EXPECT_NEAR(topLeft.y, engine.lineTop(1), 0.5f);
    EXPECT_GT(topLeft.x, 0.0f);

    const TextPosition hit = engine.hitTestPoint(newui::Point(1.0f, engine.lineTop(2) + 2.0f));
    ASSERT_TRUE(hit.isValid());
    EXPECT_EQ(hit.offset(), 13u);

    // Past the end of a line lands before its break, not on the next line.
    const TextPosition end = engine.hitTestPoint(newui::Point(480.0f, engine.lineTop(0) + 2.0f));
    EXPECT_EQ(end.offset(), 5u);
    // Below everything: the last line.
    EXPECT_EQ(engine.lineAt(engine.hitTestPoint(newui::Point(1.0f, 1000.0f)).offset()), 2u);

    const TextRange line = engine.lineRange(TextPosition(9));
    EXPECT_EQ(line.start(), 6u);
    EXPECT_EQ(line.length(), 6u);
}

TEST(TextLayoutEngine, HitTestRangeSpanningLinesCoversEachLineAndTheBreaks) {
    TextLayoutEngine engine;
    newui::Font font;
    font.setSize(16.0f);
    TextStorage storage(u"first\nsecond\nthird");
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));

    // "rst\nsecond\nth"
    const std::vector<newui::Rect> rects = engine.hitTestRange(TextRange(2, 13));
    ASSERT_EQ(rects.size(), 5u);   // three text runs + two line breaks
    EXPECT_NEAR(rects.front().top(), engine.lineTop(0), 0.5f);
    EXPECT_NEAR(rects.back().top(), engine.lineTop(2), 0.5f);
}

TEST(TextRenderer, EngineRenderDrawsOnlyTheLinesInView) {
    TextLayoutEngine engine;
    newui::Font font;
    font.setSize(16.0f);
    std::u16string text = u"X";
    for (int i = 0; i < 200; ++i) {
        text += u"\n";
    }
    text += u"X";
    TextStorage storage(text);
    ASSERT_TRUE(engine.update(storage, font, 120.0f, 40.0f));
    newui::Color black(0.0f, 0.0f, 0.0f, 1.0f);
    TextRenderer renderer;

    // Scrolled to the middle: only empty lines in view.
    BLImage middle(120, 40, BL_FORMAT_PRGB32);
    {
        BLContext ctx(middle);
        ctx.clear_all();
        renderer.render(ctx, 120, 40, engine, black, engine.lineTop(100));
        ctx.end();
    }
    EXPECT_FALSE(imageHasInk(middle));

    // Scrolled to the last line.
    BLImage last(120, 40, BL_FORMAT_PRGB32);
    {
        BLContext ctx(last);
        ctx.clear_all();
        renderer.render(ctx, 120, 40, engine, black, engine.lineTop(200));
        ctx.end();
    }
    EXPECT_TRUE(imageHasInk(last));
}

namespace {
    // "a {" / "  b" / "}" / "c", with [3, 8) - the break after '{' up to '}' - foldable.
    const char16_t* kFoldText = u"a {\n  b\n}\nc";
    TextFold blockFold(bool collapsed) {
        TextFold fold;
        fold.start = 3;
        fold.length = 5;
        fold.placeholder = u"...";
        fold.collapsed = collapsed;
        return fold;
    }
}

TEST(TextLayoutEngine, AnExpandedFoldChangesNothing) {
    TextLayoutEngine engine;
    newui::Font font;
    TextStorage storage(kFoldText);
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, true, {}, { blockFold(false) }));
    EXPECT_EQ(engine.lineCount(), 4u);
    EXPECT_TRUE(engine.placeholderRects(0.0f, 1000.0f).empty());
}

TEST(TextLayoutEngine, ACollapsedFoldJoinsItsLinesAroundThePlaceholder) {
    TextLayoutEngine engine;
    newui::Font font;
    font.setSize(16.0f);
    TextStorage storage(kFoldText);
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, true, {}, { blockFold(true) }));

    ASSERT_EQ(engine.lineCount(), 2u);
    EXPECT_EQ(engine.lineStart(0), 0u);
    EXPECT_EQ(engine.lineLength(0), 9u);   // "a {" + hidden + "}"
    EXPECT_EQ(engine.lineStart(1), 10u);
    EXPECT_EQ(engine.lineAt(6), 0u);

    // The fold's edges sit either side of the placeholder; hidden text maps to its start.
    newui::Point before, after, hidden;
    float height = 0.0f;
    engine.hitTestPosition(TextPosition(3), before, height);
    engine.hitTestPosition(TextPosition(8), after, height);
    engine.hitTestPosition(TextPosition(6), hidden, height);
    EXPECT_GT(after.x, before.x + 5.0f);
    EXPECT_NEAR(after.y, before.y, 0.5f);
    EXPECT_NEAR(hidden.x, before.x, 0.5f);

    const std::vector<newui::Rect> placeholders = engine.placeholderRects(0.0f, 1000.0f);
    ASSERT_EQ(placeholders.size(), 1u);
    const newui::Point centre(placeholders[0].left() + placeholders[0].width() / 2.0f,
        placeholders[0].top() + placeholders[0].height() / 2.0f);
    std::size_t foldStart = 0;
    EXPECT_TRUE(engine.foldAtPoint(centre, foldStart));
    EXPECT_EQ(foldStart, 3u);
    EXPECT_FALSE(engine.foldAtPoint(newui::Point(1.0f, centre.y), foldStart));

    // A click on the placeholder never lands inside the hidden text.
    const std::size_t hit = engine.hitTestPoint(centre).offset();
    EXPECT_TRUE(hit == 3u || hit == 8u);
    // Home/End span the joined line.
    const TextRange line = engine.lineRange(TextPosition(8));
    EXPECT_EQ(line.start(), 0u);
    EXPECT_EQ(line.length(), 9u);
    // A range through hidden text covers the placeholder.
    EXPECT_EQ(engine.hitTestRange(TextRange(5, 1)).size(), 1u);
}

TEST(TextLayoutEngine, CollapsingAFoldRebuildsOnlyTheJoinedLine) {
    TextLayoutEngine engine;
    newui::Font font;
    TextStorage storage(kFoldText);
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, true, {}, { blockFold(false) }));
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, true, {}, { blockFold(true) }));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 1u);
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, true, {}, { blockFold(false) }));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 3u);
}

TEST(TextLayoutEngine, FontRunsFollowTheTextAroundACollapsedFold) {
    TextLayoutEngine plainEngine;
    TextLayoutEngine boldEngine;
    newui::Font font;
    font.setSize(16.0f);
    TextStorage storage(u"xx {\n hidden\n} yyyy");
    TextFold fold;
    fold.start = 4;
    fold.length = 9;
    fold.collapsed = true;
    TextFontRun bold;
    bold.start = 13;   // "} yyyy"
    bold.length = 6;
    bold.bold = true;
    ASSERT_TRUE(plainEngine.update(storage, font, 500.0f, 200.0f, true, {}, { fold }));
    ASSERT_TRUE(boldEngine.update(storage, font, 500.0f, 200.0f, true, { bold }, { fold }));

    newui::Point plainEnd, boldEnd, plainFold, boldFold;
    float height = 0.0f;
    plainEngine.hitTestPosition(TextPosition(19), plainEnd, height);
    boldEngine.hitTestPosition(TextPosition(19), boldEnd, height);
    plainEngine.hitTestPosition(TextPosition(13), plainFold, height);
    boldEngine.hitTestPosition(TextPosition(13), boldFold, height);
    EXPECT_NEAR(boldFold.x, plainFold.x, 0.5f) << "text before the run is unchanged";
    EXPECT_GT(boldEnd.x, plainEnd.x) << "the run lands on the text after the fold";
}

// ---- inlays: text laid out inline that isn't part of the document ----

namespace {
    newui::text::TextInlay inlayAt(std::size_t offset, const char16_t* text) {
        newui::text::TextInlay inlay;
        inlay.offset = offset;
        inlay.text = text;
        inlay.background = newui::Color(0.5f, 0.5f, 0.5f, 0.25f);
        return inlay;
    }

    float caretX(const TextLayoutEngine& engine, std::size_t offset) {
        newui::Point at;
        float height = 0.0f;
        engine.hitTestPosition(TextPosition(offset), at, height);
        return at.x;
    }
}

TEST(TextLayoutEngine, AnInlayPushesWhatFollowsOverButTheTextStaysTheSame) {
    newui::Font font;
    font.setSize(16.0f);
    TextStorage storage(u"int x = old;\nnext");
    TextLayoutEngine plain;
    ASSERT_TRUE(plain.update(storage, font, 500.0f, 200.0f, false));
    TextLayoutEngine withInlay;
    ASSERT_TRUE(withInlay.update(storage, font, 500.0f, 200.0f, false, {}, {}, 4, { inlayAt(11, u"fresh") }));

    EXPECT_EQ(withInlay.lineCount(), 2u);
    EXPECT_EQ(withInlay.lineLength(0), 12u) << "the inlay is not text";
    EXPECT_NEAR(caretX(withInlay, 11), caretX(plain, 11), 0.5f) << "a caret at the inlay's offset sits before it";
    EXPECT_GT(caretX(withInlay, 12), caretX(plain, 12) + 10.0f) << "what follows moved over";
    EXPECT_GT(withInlay.contentWidth(), plain.contentWidth());
    EXPECT_NEAR(caretX(withInlay, 3), caretX(plain, 3), 0.5f) << "before it, nothing moved";
}

TEST(TextLayoutEngine, AnInlayIsNotSelectedNotAFoldAndAClickOnItLandsAtItsOffset) {
    newui::Font font;
    font.setSize(16.0f);
    TextStorage storage(u"abc def");
    TextLayoutEngine engine;
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, {}, {}, 4, { inlayAt(3, u"XYZXYZ") }));

    const std::vector<newui::text::InlayRect> inlays = engine.inlayRects(0.0f, 1000.0f);
    ASSERT_EQ(inlays.size(), 1u);
    EXPECT_FALSE(inlays[0].background.isNull());
    EXPECT_TRUE(engine.placeholderRects(0.0f, 1000.0f).empty()) << "fold boxes are for folds";

    const newui::Rect& rect = inlays[0].rect;
    const newui::Point centre(rect.left() + rect.width() / 2.0f, rect.top() + rect.height() / 2.0f);
    std::size_t foldStart = 0;
    EXPECT_FALSE(engine.foldAtPoint(centre, foldStart));
    EXPECT_EQ(engine.hitTestPoint(centre).offset(), 3u);

    // A selection across it covers the text either side, not the inlay.
    float covered = 0.0f;
    for (const newui::Rect& r : engine.hitTestRange(TextRange(1, 4))) {
        covered += r.width();
    }
    EXPECT_LT(covered, rect.width()) << "four narrow characters, not the six-character inlay too";
}

TEST(TextLayoutEngine, InlaysInsideACollapsedFoldAreNotShownAndAnEditKeepsTheOthers) {
    newui::Font font;
    font.setSize(16.0f);
    TextStorage storage(kFoldText);   // "a {\n  b\n}\nc"
    TextLayoutEngine engine;
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, true, {}, { blockFold(true) }, 4,
        { inlayAt(6, u"hidden"), inlayAt(11, u"shown") }));
    EXPECT_EQ(engine.inlayRects(0.0f, 1000.0f).size(), 1u);

    // An edit on another line: the inlay's line keeps its inlay (offsets moved by the caller).
    storage.insert(0, u"zz");
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, true, {}, { [] { TextFold f = blockFold(true); f.start += 2; return f; }() }, 4,
        { inlayAt(8, u"hidden"), inlayAt(13, u"shown") }));
    const auto after = engine.inlayRects(0.0f, 1000.0f);
    ASSERT_EQ(after.size(), 1u);
    TextLayoutEngine fresh;
    ASSERT_TRUE(fresh.update(storage, font, 500.0f, 200.0f, true, {}, { [] { TextFold f = blockFold(true); f.start += 2; return f; }() }, 4,
        { inlayAt(8, u"hidden"), inlayAt(13, u"shown") }));
    const auto expected = fresh.inlayRects(0.0f, 1000.0f);
    ASSERT_EQ(expected.size(), 1u);
    EXPECT_NEAR(after[0].rect.left(), expected[0].rect.left(), 0.5f);
    EXPECT_NEAR(after[0].rect.top(), expected[0].rect.top(), 0.5f);
}

TEST(TextLayoutEngine, ChangingOnlyTheInlaysRelaysTheLine) {
    newui::Font font;
    TextStorage storage(u"one\ntwo");
    TextLayoutEngine engine;
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false));
    const float before = caretX(engine, 7);
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, {}, {}, 4, { inlayAt(4, u"ghost ") }));
    EXPECT_GT(caretX(engine, 7), before + 5.0f);
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false));
    EXPECT_NEAR(caretX(engine, 7), before, 0.5f) << "and dropping them puts it back";
}
