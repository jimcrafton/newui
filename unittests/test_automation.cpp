#include "newui/automation.h"
#include "newui/win32/winheaders.h"
#include "newui/controls.h"
#include "newui/dialogs.h"
#include "newui/menus.h"
#include "newui/rootview.h"
#include "newui/runloop.h"
#include "newui/segmentedcontrol.h"
#include "newui/uiinputmanager.h"

#include <gtest/gtest.h>

#include <string>

using namespace newui;

extern void registerReflectionData();

namespace {

// A headless RootView (no HWND) holding one named TextControl, as the other view tests do.
struct AutomationFixture : public ::testing::Test {
    RootView* root = nullptr;
    TextControl* editor = nullptr;

    void SetUp() override {
        root = new RootView(nullptr, Rect(0, 0, 400, 300), "autoRoot");
        editor = new TextControl();
        editor->setName("autoEditor");
        editor->setBounds(Rect(10, 20, 200, 100));
        editor->setText(u"hello \"world\"");
        root->addChild(editor);
        Automation::expose(*root);
    }

    void TearDown() override {
        root->destroy();
    }
};

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

}

TEST(AutomationIdle, SaysTheLastMarkerKeyThatCameInAndKeepsItFromTheApp) {
    RunLoop& loop = RunLoop::current();
    ASSERT_TRUE(Automation::start("newuiTestMark" + std::to_string(::GetCurrentProcessId()), loop));
    ::PostThreadMessageW(::GetCurrentThreadId(), WM_KEYUP, 0xE8, LPARAM(7) << 16);
    MSG message = {};
    EXPECT_TRUE(::PeekMessageW(&message, nullptr, WM_KEYUP, WM_KEYUP, PM_NOREMOVE));
    EXPECT_FALSE(contains(Automation::handle("{\"cmd\":\"idle\"}"), "\"inputMark\":7")) << "still in the queue";
    EXPECT_TRUE(::PeekMessageW(&message, nullptr, WM_KEYUP, WM_KEYUP, PM_REMOVE));
    EXPECT_EQ(UINT(WM_NULL), message.message);
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"idle\"}"), "\"inputMark\":7"));
    Automation::stop();
}

TEST(AutomationRegistry, ADestroyedRootIsForgottenSoItsViewsAreNotLookedUpAfterwards) {
    RootView* root = new RootView(nullptr, Rect(0, 0, 200, 100), "goneRoot");
    TextControl* child = new TextControl();
    child->setName("goneChild");
    child->setBounds(Rect(0, 0, 50, 20));
    root->addChild(child);
    Automation::expose(*root);
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"findView\",\"name\":\"goneChild\"}"), "\"ok\":true"));

    root->destroy();
    delete root;
    const std::string answer = Automation::handle("{\"cmd\":\"findView\",\"name\":\"goneChild\"}");
    EXPECT_TRUE(contains(answer, "\"ok\":false")) << answer;
}

TEST_F(AutomationFixture, HelloReportsTheProtocolAndEchoesTheId) {
    std::string answer = Automation::handle("{\"id\":7,\"cmd\":\"hello\"}");
    EXPECT_TRUE(contains(answer, "\"id\":7"));
    EXPECT_TRUE(contains(answer, "\"ok\":true"));
    EXPECT_TRUE(contains(answer, "\"protocol\":1"));
}

TEST_F(AutomationFixture, FindViewReturnsTheViewsBoundsInScreenSpace) {
    std::string answer = Automation::handle("{\"cmd\":\"findView\",\"name\":\"autoEditor\"}");
    EXPECT_TRUE(contains(answer, "\"ok\":true")) << answer;
    EXPECT_TRUE(contains(answer, "\"w\":200.00")) << answer;
    EXPECT_TRUE(contains(answer, "\"h\":100.00")) << answer;
}

TEST_F(AutomationFixture, FindViewOfAMissingNameFailsWithAMessage) {
    std::string answer = Automation::handle("{\"cmd\":\"findView\",\"name\":\"nope\"}");
    EXPECT_TRUE(contains(answer, "\"ok\":false")) << answer;
    EXPECT_TRUE(contains(answer, "no view named 'nope'")) << answer;
}

TEST_F(AutomationFixture, GetTextReturnsTheEditorsTextEscaped) {
    std::string answer = Automation::handle("{\"cmd\":\"getText\",\"name\":\"autoEditor\"}");
    EXPECT_TRUE(contains(answer, "\"text\":\"hello \\\"world\\\"\"")) << answer;
}

TEST_F(AutomationFixture, AMalformedRequestAndAnUnknownCommandAreRefused) {
    EXPECT_TRUE(contains(Automation::handle("not json"), "\"ok\":false"));
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"dance\"}"), "unknown command 'dance'"));
}

TEST_F(AutomationFixture, PointerReportsWhetherTheAppHidesItAndWhereItIs) {
    UIInputManager& input = UIInputManager::instance();
    std::string answer = Automation::handle("{\"cmd\":\"pointer\"}");
    EXPECT_TRUE(contains(answer, "\"hidden\":false")) << answer;
    EXPECT_TRUE(contains(answer, "\"x\":")) << answer;
    input.hidePointer();
    answer = Automation::handle("{\"cmd\":\"pointer\"}");
    input.showPointer();
    EXPECT_TRUE(contains(answer, "\"hidden\":true")) << answer;
}

TEST_F(AutomationFixture, FocusedNamesTheFocusedView) {
    root->setFocusedSubView(editor);
    std::string answer = Automation::handle("{\"cmd\":\"focused\"}");
    EXPECT_TRUE(contains(answer, "\"name\":\"autoEditor\"")) << answer;
    EXPECT_TRUE(contains(answer, "\"type\":\"TextControl\"")) << answer;
}

#ifdef _WIN32   // the Mac's socket: test_automation_macos.mm
TEST(AutomationServer, AnswersRequestsOverTheNamedPipe) {
    RunLoop::RunLoopThread loopThread = RunLoop::runThreaded();
    loopThread.loop->waitForStart();
    ASSERT_TRUE(Automation::start("newui_automation_test", *loopThread.loop));

    HANDLE pipe = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 50 && pipe == INVALID_HANDLE_VALUE; ++attempt) {
        pipe = ::CreateFileW(L"\\\\.\\pipe\\newui_automation_test", GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            ::Sleep(20);
        }
    }
    ASSERT_NE(pipe, INVALID_HANDLE_VALUE);

    auto ask = [pipe](const std::string& request) {
        std::string line = request + "\n";
        DWORD done = 0;
        ::WriteFile(pipe, line.data(), static_cast<DWORD>(line.size()), &done, nullptr);
        std::string answer;
        char c;
        while (::ReadFile(pipe, &c, 1, &done, nullptr) && done == 1 && c != '\n') {
            answer += c;
        }
        return answer;
    };

    EXPECT_TRUE(contains(ask("{\"id\":1,\"cmd\":\"hello\"}"), "\"protocol\":1"));
    EXPECT_TRUE(contains(ask("{\"id\":2,\"cmd\":\"idle\"}"), "\"id\":2"));

    ::CloseHandle(pipe);
    Automation::stop();
    loopThread.loop->quit();
    loopThread.thread.join();
}
#endif

TEST_F(AutomationFixture, ScrollInfoReportsABarsStateAndThumb) {
    auto* scroll = new ScrollView();
    scroll->setName("autoScroll");
    scroll->setBounds(Rect(0, 120, 200, 100));
    root->addChild(scroll);

    std::string answer = Automation::handle("{\"cmd\":\"scrollInfo\",\"name\":\"autoScroll\"}");
    EXPECT_TRUE(contains(answer, "\"ok\":true")) << answer;
    EXPECT_TRUE(contains(answer, "\"vValue\":0.00")) << answer;
    EXPECT_TRUE(contains(answer, "\"vh\":")) << answer;

    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"scrollInfo\",\"name\":\"autoEditor\"}"), "is not a ScrollView"));
}

TEST_F(AutomationFixture, SegmentReportsALabelAndTheSelectionAndScreenRect) {
    auto* modes = new SegmentedControl();
    modes->setName("autoModes");
    modes->setSegments({ "One", "Two", "Three" });
    modes->setBounds(Rect(0, 230, 300, 24));
    root->addChild(modes);
    modes->setSelectedIndex(2);

    std::string answer = Automation::handle("{\"cmd\":\"segment\",\"name\":\"autoModes\",\"index\":1}");
    EXPECT_TRUE(contains(answer, "\"count\":3")) << answer;
    EXPECT_TRUE(contains(answer, "\"selected\":2")) << answer;
    EXPECT_TRUE(contains(answer, "\"label\":\"Two\"")) << answer;

    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"segment\",\"name\":\"autoModes\",\"index\":9}"), "out of range"));
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"segment\",\"name\":\"autoEditor\",\"index\":0}"), "is not a SegmentedControl"));
}

TEST_F(AutomationFixture, TreeListsTheVisibleRowsWithTheirText) {
    auto* tree = new TreeView();
    tree->setName("autoTree");
    tree->setBounds(Rect(0, 260, 200, 100));
    root->addChild(tree);
    auto* model = new StringTreeModel();
    model->addItem("alpha");
    model->addItem("beta");
    tree->controller().setModel(model);

    std::string answer = Automation::handle("{\"cmd\":\"tree\",\"name\":\"autoTree\"}");
    EXPECT_TRUE(contains(answer, "\"count\":2")) << answer;
    EXPECT_TRUE(contains(answer, "\"text\":\"alpha\"")) << answer;
    EXPECT_TRUE(contains(answer, "\"text\":\"beta\"")) << answer;
    EXPECT_TRUE(contains(answer, "\"hasChildren\":false")) << answer;
    EXPECT_TRUE(contains(answer, "\"h\":")) << answer;
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"tree\",\"name\":\"autoEditor\"}"), "is not a TreeView"));
}

TEST_F(AutomationFixture, DescribeAndGetReadReflectedProperties) {
    registerReflectionData();   // idempotent; reflection lookups find nothing without it
    std::string described = Automation::handle("{\"cmd\":\"describe\",\"name\":\"autoEditor\"}");
    EXPECT_TRUE(contains(described, "\"ok\":true")) << described;
    EXPECT_TRUE(contains(described, "\"type\":\"TextControl\"")) << described;
    EXPECT_TRUE(contains(described, "\"name\":\"autoEditor\"")) << described;

    std::string one = Automation::handle("{\"cmd\":\"get\",\"name\":\"autoEditor\",\"property\":\"name\"}");
    EXPECT_TRUE(contains(one, "\"value\":\"autoEditor\"")) << one;
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"get\",\"name\":\"autoEditor\",\"property\":\"nope\"}"), "no reflected property 'nope'"));
}

// An object-valued property (a Size) comes back as a JSON object with every field, not refused.
TEST_F(AutomationFixture, GetReportsAnObjectValuedPropertyAsJson) {
    registerReflectionData();
    editor->setDesiredSize(Size(120, 32));
    std::string size = Automation::handle("{\"cmd\":\"get\",\"name\":\"autoEditor\",\"property\":\"desiredSize\"}");
    EXPECT_TRUE(contains(size, "\"ok\":true")) << size;
    EXPECT_TRUE(contains(size, "\"width\":120")) << size;
    EXPECT_TRUE(contains(size, "\"height\":32")) << size;
}

TEST_F(AutomationFixture, CaretReportsALineAndColumn) {
    editor->setText(u"one\ntwo\nthree\n");
    editor->caret().setPosition(text::TextPosition(5));   // "two": the 2nd character of line 2

    std::string answer = Automation::handle("{\"cmd\":\"caret\",\"name\":\"autoEditor\"}");
    EXPECT_TRUE(contains(answer, "\"line\":2")) << answer;
    EXPECT_TRUE(contains(answer, "\"column\":2")) << answer;
    EXPECT_TRUE(contains(answer, "\"offset\":5")) << answer;
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"caret\",\"name\":\"autoRoot\"}"), "is not a TextControl"));
}

TEST_F(AutomationFixture, MenuBarListsItsTopLevelButtons) {
    auto* bar = new MenuBar();
    bar->setName("autoBar");
    bar->setBounds(Rect(0, 0, 300, 24));
    bar->setMenuItems({ new MenuItem("&File"), new MenuItem("&Edit") });
    root->addChild(bar);

    std::string answer = Automation::handle("{\"cmd\":\"menuBar\",\"name\":\"autoBar\"}");
    EXPECT_TRUE(contains(answer, "\"text\":\"File\"")) << answer;
    EXPECT_TRUE(contains(answer, "\"text\":\"Edit\"")) << answer;
#ifdef _WIN32   // TODO(macport): popupMenu
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"popupMenu\"}"), "no menu is open"));
#endif
}

TEST(Automation, AnswersTheNextFileDialogsInOrder) {
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"answerFileDialog\"}"), "\"ok\":false")) << "it needs a path";
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"answerFileDialog\",\"path\":\"a.txt\"}"), "\"ok\":true"));
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"answerFileDialog\",\"path\":\"b.txt\"}"), "\"ok\":true"));
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"fileDialogAnswers\"}"), "\"waiting\":2"));

    std::string path;
    EXPECT_TRUE(Dialog::showOpenFile(nullptr, FileDialogOptions(), path));
    EXPECT_EQ(path, "a.txt");
    EXPECT_TRUE(Dialog::showSaveFile(nullptr, FileDialogOptions(), path));
    EXPECT_EQ(path, "b.txt");
    EXPECT_TRUE(contains(Automation::handle("{\"cmd\":\"fileDialogAnswers\"}"), "\"waiting\":0"));
}
