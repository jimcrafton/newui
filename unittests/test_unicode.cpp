#include "newui/application.h"
#include "newui/componentsettings.h"
#include "newui/controls.h"
#include "newui/dialogs.h"
#include "newui/frame.h"
#include "newui/keyboard_constants.h"
#include "newui/popupframe.h"
#include "newui/rootview.h"
#include "newui/textfolding.h"
#include "newui/texthistory.h"
#include "newui/toolframe.h"
#include "newui/utils.h"
#include "testowner.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace {

    const wchar_t* const kEAcute = L"\u00e9";
    const wchar_t* const kOmega = L"\u03a9";
    const wchar_t* const kZhe = L"\u0416";
    const wchar_t* const kZhong = L"\u4e2d";
    const std::wstring kGrin = L"\xd83d\xde00";
    const std::wstring kAccented = L"e\u0301";
    const std::wstring kFamily = L"\xd83d\xdc68\u200d\xd83d\xdc69\u200d\xd83d\xdc67";
    const std::wstring kWavingDark = L"\xd83d\xdc4b\xd83c\xdfff";

    void sendChar(newui::RootView& root, WPARAM unit) {
        ::SendMessageW(root.windowHandle(), WM_CHAR, unit, 1);
    }

    // A root view in a hidden window of its own, with a field that has the focus and an undo history.
    class UnicodeTyping : public ::testing::Test {
    protected:
        void SetUp() override {
            HINSTANCE module = ::GetModuleHandleW(nullptr);
            parent_ = ::CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, module, nullptr);
            ASSERT_NE(parent_, nullptr);
            root_ = owner_.make<newui::RootView>(parent_, module, newui::Rect(0, 0, 400, 100), "unicodeRoot");
            ASSERT_TRUE(root_->initialize());
            field_ = new newui::TextField();
            root_->addChild(field_);
            field_->setBounds(newui::Rect(0, 0, 350, 24));
            root_->setFocusedSubView(field_);
            root_->onKeyPress.add([this](newui::View&, std::uint32_t, int ch, int, std::uint32_t) {
                pressed_.push_back(ch);
                return newui::SyncReturn::Ignored;
            });
        }

        void TearDown() override {
            if (root_ != nullptr) {
                root_->free();
            }
            ::DestroyWindow(parent_);
        }

        void type(const std::wstring& text) {
            for (wchar_t unit : text) {
                sendChar(*root_, unit);
            }
        }

        void key(std::uint32_t code, std::uint32_t mask = 0) { controller().handleKeyDown(mask, 0, 1, code); }

        newui::TextController& controller() { return field_->controller(); }
        std::size_t caret() { return controller().caret().position().offset(); }
        std::wstring selected() {
            const auto& selection = controller().selection();
            return selection.isEmpty() ? std::wstring() : controller().model().storage().substring(selection.ranges()[0]);
        }
        void setText(const std::wstring& text) {
            field_->setText(text);
            key(newui::vkEnd, newui::kmCtrl);
        }

        TestOwner owner_;
        HWND parent_ = nullptr;
        newui::RootView* root_ = nullptr;
        newui::TextField* field_ = nullptr;
        std::vector<int> pressed_;
    };

}

TEST_F(UnicodeTyping, ACharacterReachesTheKeyPressAsOneCodePoint) {
    type(std::wstring(kEAcute) + kOmega + kZhe + kZhong + kGrin);
    EXPECT_EQ(pressed_, (std::vector<int>{0xE9, 0x3A9, 0x416, 0x4E2D, 0x1F600}));
}

TEST_F(UnicodeTyping, HalfACharacterOnItsOwnIsDropped) {
    sendChar(*root_, 0xDE00);
    sendChar(*root_, 0xD83D);
    sendChar(*root_, L'a');
    sendChar(*root_, 0xDE00);
    EXPECT_EQ(pressed_, (std::vector<int>{L'a'}));
    sendChar(*root_, 0xD83D);
    sendChar(*root_, 0xD83D);
    sendChar(*root_, 0xDE00);
    EXPECT_EQ(pressed_, (std::vector<int>{L'a', 0x1F600})) << "the later first half counts";
    EXPECT_EQ(field_->text(), L"a" + kGrin);
}

TEST_F(UnicodeTyping, TheHalvesAreJoinedAcrossTheKeyMessagesBetweenThem) {
    sendChar(*root_, 0xD83D);
    ::SendMessageW(root_->windowHandle(), WM_KEYUP, VK_PACKET, 0xC0000001);
    ::SendMessageW(root_->windowHandle(), WM_KEYDOWN, VK_PACKET, 1);
    sendChar(*root_, 0xDE00);
    EXPECT_EQ(field_->text(), kGrin);
}

TEST_F(UnicodeTyping, ACharacterWhoseScanCodeReadsAsTabIsStillTyped) {
    ::SendMessageW(root_->windowHandle(), WM_CHAR, 0x416, 1 | (0x0F << 16));
    EXPECT_EQ(field_->text(), kZhe);
}

TEST_F(UnicodeTyping, ADeadKeyAndAnAltLetterTypeNothing) {
    ::SendMessageW(root_->windowHandle(), WM_DEADCHAR, 0xB4, 1);
    ::SendMessageW(root_->windowHandle(), WM_SYSCHAR, L'x', 1 | (1 << 29));
    ::SendMessageW(root_->windowHandle(), WM_SYSDEADCHAR, 0xB4, 1 | (1 << 29));
    EXPECT_TRUE(pressed_.empty());
    sendChar(*root_, 0xE9);
    EXPECT_EQ(field_->text(), kEAcute) << "the composed character follows as an ordinary WM_CHAR";
}

TEST_F(UnicodeTyping, AFieldTakesAnyCharacterAndStoresUtf8) {
    type(std::wstring(kEAcute) + kOmega + kZhe + kZhong + kGrin + kAccented);
    EXPECT_EQ(newui::wideToUtf8(field_->text()), "\xC3\xA9\xCE\xA9\xD0\x96\xE4\xB8\xAD\xF0\x9F\x98\x80" "e\xCC\x81");
    EXPECT_EQ(caret(), field_->text().size());
}

TEST_F(UnicodeTyping, TheArrowsStepOverWholeCharacters) {
    const std::vector<std::wstring> parts{L"a", kEAcute, kOmega, kZhe, kZhong, kGrin, kAccented, kFamily, kWavingDark, L"z"};
    std::wstring text;
    std::vector<std::size_t> edges{0};
    for (const std::wstring& part : parts) {
        text += part;
        edges.push_back(text.size());
    }
    setText(text);
    std::vector<std::size_t> back{caret()};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        key(newui::vkLeftArrow);
        back.insert(back.begin(), caret());
    }
    EXPECT_EQ(back, edges);
    std::vector<std::size_t> forth{caret()};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        key(newui::vkRightArrow);
        forth.push_back(caret());
    }
    EXPECT_EQ(forth, edges);
}

TEST_F(UnicodeTyping, ShiftAndAnArrowSelectWholeCharacters) {
    setText(L"a" + kGrin + kAccented);
    key(newui::vkLeftArrow, newui::kmShift);
    EXPECT_EQ(selected(), kAccented);
    key(newui::vkLeftArrow, newui::kmShift);
    EXPECT_EQ(selected(), kGrin + kAccented);
    key(newui::vkRightArrow, newui::kmShift);
    EXPECT_EQ(selected(), kAccented);
    key(newui::vkHome);
    key(newui::vkRightArrow);
    key(newui::vkRightArrow, newui::kmShift);
    EXPECT_EQ(selected(), kGrin);
}

TEST_F(UnicodeTyping, BackspaceTakesTheAccentFirstAndAnEmojiWhole) {
    setText(kGrin + kFamily + kWavingDark + kZhong + kAccented);
    key(newui::vkBackSpace);
    EXPECT_EQ(field_->text(), kGrin + kFamily + kWavingDark + kZhong + L"e");
    key(newui::vkBackSpace);
    key(newui::vkBackSpace);
    EXPECT_EQ(field_->text(), kGrin + kFamily + kWavingDark);
    key(newui::vkBackSpace);
    EXPECT_EQ(field_->text(), kGrin + kFamily);
    key(newui::vkBackSpace);
    EXPECT_EQ(field_->text(), kGrin);
    key(newui::vkBackSpace);
    EXPECT_TRUE(field_->text().empty());
    EXPECT_EQ(caret(), 0u);
}

TEST_F(UnicodeTyping, DeleteTakesTheWholeCharacterAfterTheCaret) {
    setText(kAccented + kGrin + kFamily + kOmega);
    key(newui::vkHome);
    key(newui::vkDelete);
    EXPECT_EQ(field_->text(), kGrin + kFamily + kOmega);
    key(newui::vkDelete);
    EXPECT_EQ(field_->text(), kFamily + kOmega);
    key(newui::vkDelete);
    EXPECT_EQ(field_->text(), kOmega);
}

TEST_F(UnicodeTyping, CtrlAndAnArrowMoveByWords) {
    const std::wstring first = L"caf" + kAccented;
    const std::wstring second = std::wstring(kOmega) + kZhe;
    setText(first + L" " + second + L"  " + kGrin + L" end");
    key(newui::vkHome);
    std::vector<std::size_t> stops;
    for (int i = 0; i < 4; ++i) {
        key(newui::vkRightArrow, newui::kmCtrl);
        stops.push_back(caret());
    }
    const std::size_t secondAt = first.size() + 1;
    const std::size_t emojiAt = secondAt + second.size() + 2;
    const std::size_t endAt = emojiAt + kGrin.size() + 1;
    EXPECT_EQ(stops, (std::vector<std::size_t>{secondAt, emojiAt, endAt, endAt + 3}));
    stops.clear();
    for (int i = 0; i < 4; ++i) {
        key(newui::vkLeftArrow, newui::kmCtrl);
        stops.push_back(caret());
    }
    EXPECT_EQ(stops, (std::vector<std::size_t>{endAt, emojiAt, secondAt, 0}));
    key(newui::vkRightArrow, newui::kmCtrl | newui::kmShift);
    EXPECT_EQ(selected(), first + L" ");
}

TEST_F(UnicodeTyping, ADoubleClickSelectsAWordWithItsAccents) {
    setText(kAccented + kOmega + L" x");
    controller().ensureLayoutUpToDate();
    controller().handleMouseDblClick(newui::Point(controller().textArea().left() + 3.0f, 12.0f), 0, 0);
    EXPECT_EQ(selected(), kAccented + kOmega);
}

TEST_F(UnicodeTyping, OverwritingReplacesAWholeCharacter) {
    setText(kGrin + kAccented + L"b");
    key(newui::vkHome);
    controller().setOverwriteMode(true);
    type(kOmega);
    EXPECT_EQ(field_->text(), kOmega + kAccented + L"b");
    type(kGrin);
    EXPECT_EQ(field_->text(), kOmega + kGrin + L"b");
    EXPECT_EQ(caret(), 3u);
}

TEST_F(UnicodeTyping, AFullFieldRefusesAPairWholeAndTheCaretStays) {
    field_->inputTraits().setMaxLength(2);
    type(L"a" + kGrin);
    EXPECT_EQ(field_->text(), L"a");
    EXPECT_EQ(caret(), 1u);
}

TEST_F(UnicodeTyping, UndoTakesBackWholeCharacters) {
    controller().setModel(new newui::text::HistoryTextModel());
    type(kGrin + kGrin);
    key(newui::vkBackSpace);
    EXPECT_EQ(field_->text(), kGrin);
    key(newui::vkLetterZ, newui::kmCtrl);
    EXPECT_TRUE(field_->text().empty()) << "the run of emoji, one taken back, is one step";
    type(kGrin);
    type(std::wstring(kOmega) + kZhe);
    key(newui::vkLetterZ, newui::kmCtrl);
    EXPECT_EQ(field_->text(), kGrin) << "a run of letters is one step";
    key(newui::vkLetterY, newui::kmCtrl);
    EXPECT_EQ(field_->text(), kGrin + kOmega + kZhe);
}

TEST_F(UnicodeTyping, AWindowsLineBreakIsOneStep) {
    auto* text = new newui::TextControl();
    root_->addChild(text);
    text->setBounds(newui::Rect(0, 30, 350, 60));
    text->setText(L"a\r\nb");
    auto& editor = text->controller();
    editor.handleKeyDown(newui::kmCtrl, 0, 1, newui::vkHome);
    editor.handleKeyDown(0, 0, 1, newui::vkRightArrow);
    editor.handleKeyDown(0, 0, 1, newui::vkRightArrow);
    EXPECT_EQ(editor.caret().position().offset(), 3u);
    editor.handleKeyDown(0, 0, 1, newui::vkLeftArrow);
    EXPECT_EQ(editor.caret().position().offset(), 1u);
    editor.handleKeyDown(0, 0, 1, newui::vkRightArrow);
    editor.handleKeyDown(0, 0, 1, newui::vkBackSpace);
    EXPECT_EQ(text->text(), L"ab");
}

TEST_F(UnicodeTyping, ALigatureOfLettersIsStillOneStepPerLetter) {
    for (const char* name : {"Calibri", "Gabriola", "Segoe UI"}) {
        field_->setFont(newui::Font(name, 16.0f));
        setText(L"office");
        for (std::size_t expected = 6; expected-- > 0;) {
            key(newui::vkLeftArrow);
            EXPECT_EQ(caret(), expected) << name;
        }
    }
}

TEST(UnicodeWindows, EveryWindowIsUnicodeAndATitleRoundTrips) {
    const std::string title = "\xCE\xA9 \xE4\xB8\xAD \xF0\x9F\x98\x80";
    const auto titleOf = [](HWND window) {
        wchar_t buffer[64] = {};
        ::GetWindowTextW(window, buffer, 64);
        return newui::wideToUtf8(buffer);
    };
    auto* frame = newui::Application::instance().createFrame<newui::Frame>();
    frame->setTitle(title);
    ASSERT_TRUE(frame->initialize());
    ::ShowWindow(frame->frameHandle(), SW_HIDE);
    EXPECT_TRUE(::IsWindowUnicode(frame->frameHandle()));
    EXPECT_TRUE(::IsWindowUnicode(frame->rootView().windowHandle()));
    EXPECT_EQ(titleOf(frame->frameHandle()), title) << "given at creation";
    frame->setTitle("\xD0\x96 " + title);
    EXPECT_EQ(titleOf(frame->frameHandle()), "\xD0\x96 " + title) << "changed later";

    auto* tool = frame->createOwned<newui::ToolFrame>();
    tool->setTitle(title);
    ASSERT_TRUE(tool->initialize(frame->frameHandle()));
    EXPECT_TRUE(::IsWindowUnicode(tool->frameHandle()));
    EXPECT_EQ(titleOf(tool->frameHandle()), title);

    auto* popup = frame->createOwned<newui::PopupFrame>();
    ASSERT_TRUE(popup->initialize(frame->frameHandle()));
    EXPECT_TRUE(::IsWindowUnicode(popup->frameHandle()));

    {
        newui::Dialog dialog;
        dialog.setTitle(title);
        ASSERT_TRUE(dialog.show());
        EXPECT_TRUE(::IsWindowUnicode(dialog.dialogHandle()));
        EXPECT_EQ(titleOf(dialog.dialogHandle()), title);
        ::SendMessageW(dialog.dialogHandle(), WM_CLOSE, 0, 0);
    }

    frame->free();
    MSG message;
    while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        ::DispatchMessageW(&message);
    }
}

TEST(UnicodeWindows, ASettingNameArrivesWhole) {
    auto* frame = newui::Application::instance().createFrame<newui::Frame>();
    ASSERT_TRUE(frame->initialize());
    ::ShowWindow(frame->frameHandle(), SW_HIDE);
    std::string seen;
    auto connection = newui::Application::instance().onSettingChange.add([&seen](newui::Application&, std::uint32_t, const std::string& name) {
        seen = name;
        return newui::SyncReturn::Handled;
    });
    ::SendMessageW(frame->frameHandle(), WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"Policy \u03a9"));
    EXPECT_EQ(seen, "Policy \xCE\xA9");
    newui::Application::instance().onSettingChange.remove(connection);
    frame->free();
    MSG message;
    while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        ::DispatchMessageW(&message);
    }
}

// ---- File names ----

TEST(UnicodeFileNames, NarrowPathsAreUtf8) {
    const std::string name = "newuiFileName-" + std::to_string(::GetCurrentProcessId()) + "-\xD0\x96 \xE4\xB8\xAD \xCE\xA9 \xF0\x9F\x98\x80.txt";
    const std::filesystem::path wide = std::filesystem::temp_directory_path() / newui::utf8ToWide(name);
    EXPECT_EQ(::GetACP(), UINT(CP_UTF8));
    EXPECT_EQ(std::filesystem::path(name).wstring(), newui::utf8ToWide(name));
    EXPECT_EQ(wide.string(), newui::wideToUtf8(wide.wstring()));

    std::ofstream(wide.string()) << "stream";
    EXPECT_TRUE(std::filesystem::exists(wide)) << "a stream opened by a narrow name";
    std::FILE* file = nullptr;
    ASSERT_EQ(::fopen_s(&file, wide.string().c_str(), "rb"), 0);
    char text[16] = {};
    EXPECT_EQ(std::fread(text, 1, sizeof(text), file), 6u);
    std::fclose(file);
    EXPECT_STREQ(text, "stream");
    std::filesystem::remove(wide);
}

TEST(UnicodeFileNames, SettingsAreKeptInAFolderOfAnyName) {
    const std::filesystem::path folder = std::filesystem::temp_directory_path()
        / newui::utf8ToWide("newuiSettings-" + std::to_string(::GetCurrentProcessId()) + "-\xD0\x96");
    const std::string file = (folder / newui::utf8ToWide("\xE6\x97\xA5\xE6\x9C\xAC.json")).u8string();
    newui::SettingsStore store(file);
    store.set("window", "title", std::string("\xCE\xA9"));
    ASSERT_TRUE(store.save());
    EXPECT_TRUE(std::filesystem::exists(folder / L"\u65e5\u672c.json"));
    newui::SettingsStore again(file);
    ASSERT_TRUE(again.load());
    ASSERT_NE(again.find("window", "title"), nullptr);
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
}
