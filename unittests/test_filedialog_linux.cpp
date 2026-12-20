// The file dialog newui draws where the desktop has no file chooser (src/common/filedialog.h), without a compositor:
// which names a filter lets through, what a folder lists, how typed paths resolve, and the dialog itself driven through
// its views (choosing, typing a folder, Save's extension, several files, a folder). Showing it needs a compositor:
// examples/tests/gui/test_dialogs1_gui.py (NEWUI_FILE_DIALOG=newui).
#include "newui/controls.h"
#include "newui/dialogs.h"
#include "newui/rootview.h"
#include "newui/utils.h"
#include "../src/common/filedialog.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace newui;
using namespace newui::detail;
namespace fs = std::filesystem;

namespace {

    View* findNamed(View& view, const std::string& name) {
        if (view.name() == name) {
            return &view;
        }
        for (View* child : view.childViews()) {
            if (View* found = findNamed(*child, name)) {
                return found;
            }
        }
        return nullptr;
    }

    template <typename T>
    T* named(Dialog& dialog, const std::string& name) {
        return dynamic_cast<T*>(findNamed(dialog.rootView(), name));
    }

    std::vector<std::string> names(const std::vector<FileDialogEntry>& entries) {
        std::vector<std::string> out;
        for (const FileDialogEntry& entry : entries) {
            out.push_back(entry.folder ? entry.name + "/" : entry.name);
        }
        return out;
    }

    std::string fieldText(TextField* field) { return utf16ToUtf8(field->text()); }

    // A folder: a.txt, B.md, c.log, .hidden, sub/ (with inner.txt), Zed/.
    class FileDialogFolder : public testing::Test {
    protected:
        void SetUp() override {
            std::string pattern = (fs::temp_directory_path() / "newui-filedialog-XXXXXX").string();
            ASSERT_NE(mkdtemp(pattern.data()), nullptr);
            root = pattern;
            for (const char* file : { "a.txt", "B.md", "c.log", ".hidden", "sub/inner.txt" }) {
                fs::create_directories(fs::path(root / file).parent_path());
                std::ofstream(root / file) << file;
            }
            fs::create_directory(root / "Zed");
        }
        void TearDown() override { fs::remove_all(root); }
        std::string at(const std::string& name) const { return (root / name).string(); }

        FileDialogOptions options() const {
            FileDialogOptions o;
            o.initialDirectory = root.string();
            return o;
        }

        fs::path root;
    };

}

TEST(LinuxFileDialog, PatternsMatchAnyCase) {
    EXPECT_TRUE(fileDialogMatches("notes.TXT", "*.txt"));
    EXPECT_TRUE(fileDialogMatches("readme.md", "*.txt;*.md"));
    EXPECT_TRUE(fileDialogMatches("readme.md", " *.txt ; *.md "));
    EXPECT_FALSE(fileDialogMatches("image.png", "*.txt;*.md"));
    EXPECT_TRUE(fileDialogMatches("a1.log", "a?.log"));
    EXPECT_FALSE(fileDialogMatches("a12.log", "a?.log"));
    EXPECT_TRUE(fileDialogMatches("Makefile", "*.*"));
    EXPECT_TRUE(fileDialogMatches("Makefile", "*"));
    EXPECT_TRUE(fileDialogMatches("anything", ""));
    EXPECT_TRUE(fileDialogMatches("x.tar.gz", "*.gz"));
}

TEST(LinuxFileDialog, PathsResolveFromTheFolder) {
    EXPECT_EQ(fileDialogResolve("/home/u", "notes.txt"), "/home/u/notes.txt");
    EXPECT_EQ(fileDialogResolve("/home/u", "../v/x"), "/home/v/x");
    EXPECT_EQ(fileDialogResolve("/home/u", "/etc/hosts"), "/etc/hosts");
    EXPECT_EQ(fileDialogResolve("/home/u", "  sub/ "), "/home/u/sub");
    EXPECT_EQ(fileDialogResolve("/home/u", "/"), "/");
    EXPECT_EQ(fileDialogResolve("/home/u", "~"), fileDialogResolve("/", SpecialFolders::home()));
    EXPECT_EQ(fileDialogResolve("/x", "~/Documents"), fileDialogResolve("/", SpecialFolders::home() + "/Documents"));
    EXPECT_EQ(fileDialogParent("/home/u"), "/home");
    EXPECT_EQ(fileDialogParent("/home"), "/");
    EXPECT_EQ(fileDialogParent("/"), "/");
}

TEST(LinuxFileDialog, SaveAddsTheExtensionOnlyToANameWithout) {
    EXPECT_EQ(fileDialogWithExtension("/d/notes", "txt"), "/d/notes.txt");
    EXPECT_EQ(fileDialogWithExtension("/d/notes.md", "txt"), "/d/notes.md");
    EXPECT_EQ(fileDialogWithExtension("/d.x/notes", "txt"), "/d.x/notes.txt");
    EXPECT_EQ(fileDialogWithExtension("/d/notes", ""), "/d/notes");
}

TEST_F(FileDialogFolder, FoldersFirstThenFilesByNameWithoutHiddenOnes) {
    bool ok = false;
    EXPECT_EQ(names(fileDialogEntries(root.string(), "", false, ok)),
              (std::vector<std::string>{ "sub/", "Zed/", "a.txt", "B.md", "c.log" }));
    EXPECT_TRUE(ok);
    EXPECT_EQ(names(fileDialogEntries(root.string(), "*.txt;*.md", false, ok)),
              (std::vector<std::string>{ "sub/", "Zed/", "a.txt", "B.md" }));
    EXPECT_EQ(names(fileDialogEntries(root.string(), "", true, ok)), (std::vector<std::string>{ "sub/", "Zed/" }));
    fileDialogEntries(at("missing"), "", false, ok);
    EXPECT_FALSE(ok);
}

TEST(LinuxFileDialog, SizesAreShownInDecimalUnitsWithThreeFigures) {
    EXPECT_EQ(fileDialogSizeText(0), "0 bytes");
    EXPECT_EQ(fileDialogSizeText(1), "1 byte");
    EXPECT_EQ(fileDialogSizeText(999), "999 bytes");
    EXPECT_EQ(fileDialogSizeText(1000), "1.0 kB");
    EXPECT_EQ(fileDialogSizeText(1536), "1.5 kB");
    EXPECT_EQ(fileDialogSizeText(99949), "99.9 kB");
    EXPECT_EQ(fileDialogSizeText(234000), "234 kB");
    EXPECT_EQ(fileDialogSizeText(999960), "1.0 MB") << "rounded as shown, not 1000 kB";
    EXPECT_EQ(fileDialogSizeText(12345678), "12.3 MB");
    EXPECT_EQ(fileDialogSizeText(4700000000ull), "4.7 GB");
}

TEST(LinuxFileDialog, DatesAreATimeTodayADayThisYearElseWithTheYear) {
    std::tm noon{};
    noon.tm_year = 2026 - 1900;
    noon.tm_mon = 11;
    noon.tm_mday = 19;
    noon.tm_hour = 12;
    noon.tm_isdst = -1;
    const std::time_t now = std::mktime(&noon);
    std::tm earlier = noon;
    earlier.tm_hour = 9;
    earlier.tm_min = 5;
    EXPECT_EQ(fileDialogDateText(std::mktime(&earlier), now), "09:05");
    std::tm march = noon;
    march.tm_mon = 2;
    march.tm_mday = 3;
    EXPECT_EQ(fileDialogDateText(std::mktime(&march), now), "Mar 3");
    std::tm lastYear = noon;
    lastYear.tm_year -= 1;
    EXPECT_EQ(fileDialogDateText(std::mktime(&lastYear), now), "Dec 19, 2025");
    EXPECT_EQ(fileDialogDateText(-1, now), "");
}

TEST_F(FileDialogFolder, EntriesHaveTheFileSizeAndWhenItChanged) {
    std::ofstream(root / "big.bin") << std::string(2500, 'x');
    bool ok = false;
    const auto entries = fileDialogEntries(root.string(), "", false, ok);
    ASSERT_TRUE(ok);
    const auto big = std::find_if(entries.begin(), entries.end(), [](const auto& e) { return e.name == "big.bin"; });
    ASSERT_NE(big, entries.end());
    EXPECT_EQ(big->size, 2500u);
    EXPECT_EQ(fileDialogSizeText(big->size), "2.5 kB");
    const std::int64_t now = std::int64_t(std::time(nullptr));
    EXPECT_NEAR(double(big->modified), double(now), 60.0);
    for (const auto& entry : entries) {
        EXPECT_GE(entry.modified, 0) << entry.name;
    }
}

TEST_F(FileDialogFolder, TheListPaintsItsRowsWithIconsSizesAndDates) {
    Dialog dialog;
    std::vector<std::string> chosen;
    const Size client = buildFileDialog(dialog, FileDialogKind::Open, false, options(), chosen);
    auto* list = named<ListView>(dialog, "fileDialogList");
    ASSERT_NE(list, nullptr);
    EXPECT_EQ(list->controller().itemCount(), 5u);
    EXPECT_GT(client.width, 0.0f);
    list->setBounds(Rect(0.0f, 0.0f, 560.0f, 200.0f));
    BLImage image(560, 200, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.fill_all(BLRgba32(0xFFFFFFFF));
    EXPECT_NO_THROW(list->paint(ctx));
    ctx.end();
    // Something is drawn at the left (the icons) and in the columns at the right (sizes and dates).
    BLImageData data;
    image.get_data(&data);
    auto inked = [&](int x0, int x1) {
        int count = 0;
        for (int y = 0; y < 200; ++y) {
            const auto* row = static_cast<const std::uint32_t*>(data.pixel_data) + y * (data.stride / 4);
            for (int x = x0; x < x1; ++x) {
                count += row[x] != 0xFFFFFFFFu;
            }
        }
        return count;
    };
    EXPECT_GT(inked(0, 24), 0);
    EXPECT_GT(inked(560 - 200, 560 - 20), 0);
}

TEST_F(FileDialogFolder, BuildsNamedViewsShowingTheFolder) {
    Dialog dialog;
    std::vector<std::string> chosen;
    FileDialogOptions o = options();
    o.filters = { { "Text", "*.txt" }, { "All", "*" } };
    const Size size = buildFileDialog(dialog, FileDialogKind::Open, false, o, chosen);
    EXPECT_GT(size.width, 0.0f);
    EXPECT_EQ(dialog.rootView().name(), "fileDialogRoot");
    for (const char* name : { "fileDialogPath", "fileDialogUp", "fileDialogPlaces", "fileDialogList", "fileDialogName",
                              "fileDialogFilter", "fileDialogOk", "fileDialogCancel" }) {
        EXPECT_NE(findNamed(dialog.rootView(), name), nullptr) << name;
    }
    EXPECT_EQ(fieldText(named<TextField>(dialog, "fileDialogPath")), root.string());
    auto* list = named<ListView>(dialog, "fileDialogList");
    EXPECT_EQ(dynamic_cast<StringListModel*>(list->model())->items(), (std::vector<std::string>{ "sub/", "Zed/", "a.txt" }));
    EXPECT_TRUE(named<Button>(dialog, "fileDialogOk")->isDefaultControl());
    EXPECT_TRUE(named<Button>(dialog, "fileDialogCancel")->isCancelControl());
    EXPECT_EQ(dialog.rootView().focusedSubView(), list);

    // Another filter lists again.
    named<DropDownList>(dialog, "fileDialogFilter")->setSelectedIndex(1);
    EXPECT_EQ(dynamic_cast<StringListModel*>(list->model())->items().size(), 5u);
}

TEST_F(FileDialogFolder, OpenChoosesTheFilePicked) {
    Dialog dialog;
    std::vector<std::string> chosen;
    buildFileDialog(dialog, FileDialogKind::Open, false, options(), chosen);
    named<ListView>(dialog, "fileDialogList")->setSelectedIndex(2);   // a.txt
    EXPECT_EQ(fieldText(named<TextField>(dialog, "fileDialogName")), "a.txt");
    named<Button>(dialog, "fileDialogOk")->click();
    EXPECT_EQ(dialog.result(), DialogResult::Ok);
    EXPECT_EQ(chosen, (std::vector<std::string>{ at("a.txt") }));
}

TEST_F(FileDialogFolder, AFolderTypedOrPickedOpensIt) {
    Dialog dialog;
    std::vector<std::string> chosen;
    buildFileDialog(dialog, FileDialogKind::Open, false, options(), chosen);
    auto* name = named<TextField>(dialog, "fileDialogName");
    name->setText(u"sub");
    named<Button>(dialog, "fileDialogOk")->click();
    EXPECT_EQ(dialog.result(), DialogResult::None);
    EXPECT_EQ(fieldText(named<TextField>(dialog, "fileDialogPath")), at("sub"));
    EXPECT_EQ(fieldText(name), "");
    auto* list = named<ListView>(dialog, "fileDialogList");
    EXPECT_EQ(dynamic_cast<StringListModel*>(list->model())->items(), (std::vector<std::string>{ "inner.txt" }));

    named<Button>(dialog, "fileDialogUp")->click();
    EXPECT_EQ(fieldText(named<TextField>(dialog, "fileDialogPath")), root.string());
    list->setSelectedIndex(1);   // Zed/: nothing in the name field, OK opens it
    named<Button>(dialog, "fileDialogOk")->click();
    EXPECT_EQ(fieldText(named<TextField>(dialog, "fileDialogPath")), at("Zed"));
    EXPECT_TRUE(chosen.empty());
}

TEST_F(FileDialogFolder, OpenTakesATypedPath) {
    Dialog dialog;
    std::vector<std::string> chosen;
    buildFileDialog(dialog, FileDialogKind::Open, false, options(), chosen);
    named<TextField>(dialog, "fileDialogName")->setText(utf8ToUtf16(at("sub/inner.txt")));
    named<Button>(dialog, "fileDialogOk")->click();
    EXPECT_EQ(chosen, (std::vector<std::string>{ at("sub/inner.txt") }));
}

TEST_F(FileDialogFolder, OpenSeveral) {
    Dialog dialog;
    std::vector<std::string> chosen;
    buildFileDialog(dialog, FileDialogKind::Open, true, options(), chosen);
    auto* list = named<ListView>(dialog, "fileDialogList");
    list->selectRange(2, 4);   // a.txt, B.md, c.log
    EXPECT_EQ(fieldText(named<TextField>(dialog, "fileDialogName")), "\"a.txt\" \"B.md\" \"c.log\"");
    named<Button>(dialog, "fileDialogOk")->click();
    EXPECT_EQ(chosen, (std::vector<std::string>{ at("a.txt"), at("B.md"), at("c.log") }));
}

TEST_F(FileDialogFolder, SaveStartsWithTheDefaultNameAndAddsTheExtension) {
    Dialog dialog;
    std::vector<std::string> chosen;
    FileDialogOptions o = options();
    o.defaultFileName = "untitled";
    o.defaultExtension = "txt";
    buildFileDialog(dialog, FileDialogKind::Save, false, o, chosen);
    auto* name = named<TextField>(dialog, "fileDialogName");
    EXPECT_EQ(fieldText(name), "untitled");
    EXPECT_EQ(dialog.rootView().focusedSubView(), name);
    named<Button>(dialog, "fileDialogOk")->click();
    EXPECT_EQ(chosen, (std::vector<std::string>{ at("untitled.txt") }));
}

TEST_F(FileDialogFolder, FolderChoosesThePickedOneOrTheOneShown) {
    {
        Dialog dialog;
        std::vector<std::string> chosen;
        buildFileDialog(dialog, FileDialogKind::Folder, false, options(), chosen);
        auto* list = named<ListView>(dialog, "fileDialogList");
        EXPECT_EQ(dynamic_cast<StringListModel*>(list->model())->items(), (std::vector<std::string>{ "sub/", "Zed/" }));
        list->setSelectedIndex(1);
        named<Button>(dialog, "fileDialogOk")->click();
        EXPECT_EQ(chosen, (std::vector<std::string>{ at("Zed") }));
    }
    {
        Dialog dialog;
        std::vector<std::string> chosen;
        buildFileDialog(dialog, FileDialogKind::Folder, false, options(), chosen);
        named<Button>(dialog, "fileDialogOk")->click();
        EXPECT_EQ(chosen, (std::vector<std::string>{ root.string() }));
    }
}

TEST_F(FileDialogFolder, CancelChoosesNothing) {
    Dialog dialog;
    std::vector<std::string> chosen;
    buildFileDialog(dialog, FileDialogKind::Open, false, options(), chosen);
    named<ListView>(dialog, "fileDialogList")->setSelectedIndex(2);
    named<Button>(dialog, "fileDialogCancel")->click();
    EXPECT_EQ(dialog.result(), DialogResult::Cancel);
    EXPECT_TRUE(chosen.empty());
}
