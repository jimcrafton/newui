#include "newui/controllers.h"
#include "newui/win32/winheaders.h"
#include "newui/models.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "testowner.h"

// Covers Document (models.h) and DocumentController (controllers.h) -
// fully headless, no real filesystem I/O (FakeDocument below simulates
// load/save success/failure via flags, same "test-local subclass"
// approach test_controllers.cpp's RecordingViewController already uses).

using namespace newui;

namespace {

int g_fakeDocumentDestructorCount = 0;

// A minimal concrete Document for testing the load()/save()/isModified()
// machinery Document itself provides - readFromFile()/writeToFile() don't
// touch a real file, just simulate success/failure and record how many
// times each was called.
class FakeDocument : public Document {
public:
    std::string content;
    bool nextLoadShouldFail = false;
    bool nextSaveShouldFail = false;
    bool setValueDuringLoad = false;
    int readFromFileCallCount = 0;
    int writeToFileCallCount = 0;

    ~FakeDocument() override { ++g_fakeDocumentDestructorCount; }

protected:
    bool readFromFile(const std::string& path) override {
        ++readFromFileCallCount;
        if (nextLoadShouldFail) {
            return false;
        }
        content = "loaded:" + path;
        if (setValueDuringLoad) {
            // Simulates a subclass that populates its own fields via
            // setValue() while loading - markModified() must not stick
            // from this (see Document::load()'s loading_ guard).
            setValue(std::any(content));
        }
        return true;
    }

    bool writeToFile(const std::string& path) override {
        ++writeToFileCallCount;
        return !nextSaveShouldFail;
    }
};

}  // namespace

// ---------------------------------------------------------------------
// Document
// ---------------------------------------------------------------------

TEST(Document, InitiallyNotModifiedNoFilePath) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();

    EXPECT_FALSE(doc.isModified());
    EXPECT_FALSE(doc.hasFilePath());
    EXPECT_EQ(doc.filePath(), "");
}

TEST(Document, LoadSuccessAdoptsPathAndClearsModified) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();

    EXPECT_TRUE(doc.load("C:/docs/a.txt"));

    EXPECT_EQ(doc.readFromFileCallCount, 1);
    EXPECT_EQ(doc.filePath(), "C:/docs/a.txt");
    EXPECT_TRUE(doc.hasFilePath());
    EXPECT_FALSE(doc.isModified());
    EXPECT_EQ(doc.content, "loaded:C:/docs/a.txt");
}

TEST(Document, LoadFailureLeavesPathAndModifiedUnchanged) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    doc.nextLoadShouldFail = true;

    EXPECT_FALSE(doc.load("C:/docs/missing.txt"));

    EXPECT_FALSE(doc.hasFilePath());
    EXPECT_FALSE(doc.isModified());
}

TEST(Document, SetValueMarksModifiedAndFiresBothDelegates) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    int onChangedCount = 0;
    int onModifiedChangedCount = 0;
    doc.onChanged.add([&onChangedCount](Model&) {
        ++onChangedCount;
        return SyncReturn::Handled;
    });
    doc.onModifiedChanged.add([&onModifiedChangedCount](Document&) {
        ++onModifiedChangedCount;
        return SyncReturn::Handled;
    });

    doc.setValue(std::any(std::string("hello")));

    EXPECT_EQ(onChangedCount, 1);
    EXPECT_EQ(onModifiedChangedCount, 1);
    EXPECT_TRUE(doc.isModified());
}

TEST(Document, MarkModifiedIsNoOpWhileLoading) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    doc.setValueDuringLoad = true;

    EXPECT_TRUE(doc.load("C:/docs/a.txt"));

    EXPECT_FALSE(doc.isModified());
}

TEST(Document, SaveWithExplicitPathAdoptsNewPathAndClearsModified) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    doc.setValue(std::any(std::string("x")));
    ASSERT_TRUE(doc.isModified());

    EXPECT_TRUE(doc.save("C:/docs/new.txt"));

    EXPECT_EQ(doc.writeToFileCallCount, 1);
    EXPECT_EQ(doc.filePath(), "C:/docs/new.txt");
    EXPECT_FALSE(doc.isModified());
}

TEST(Document, SaveUsesExistingFilePathWhenNoneGiven) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    ASSERT_TRUE(doc.load("C:/docs/a.txt"));

    EXPECT_TRUE(doc.save());

    EXPECT_EQ(doc.writeToFileCallCount, 1);
    EXPECT_EQ(doc.filePath(), "C:/docs/a.txt");
}

TEST(Document, SaveWithNoPathAndNoFilePathFailsWithoutCallingWriteToFile) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();

    EXPECT_FALSE(doc.save());
    EXPECT_EQ(doc.writeToFileCallCount, 0);
}

TEST(Document, SaveFailureLeavesModifiedAndPathUnchanged) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    doc.setValue(std::any(std::string("x")));
    doc.nextSaveShouldFail = true;

    EXPECT_FALSE(doc.save("C:/docs/new.txt"));

    EXPECT_TRUE(doc.isModified());
    EXPECT_FALSE(doc.hasFilePath());
}

TEST(Document, SaveCopyWritesWithoutAdoptingThePathOrClearingModified) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    ASSERT_TRUE(doc.load("C:/docs/mine.txt"));
    doc.setValue(std::any(std::string("edited")));

    EXPECT_TRUE(doc.saveCopy("C:/autosave/mine.txt"));

    EXPECT_EQ(doc.writeToFileCallCount, 1);
    EXPECT_EQ(doc.filePath(), "C:/docs/mine.txt");
    EXPECT_TRUE(doc.isModified());
    EXPECT_FALSE(doc.saveCopy(std::string()));
    EXPECT_EQ(doc.writeToFileCallCount, 1);
}

TEST(Document, RecoverReadsTheCopyAsTheOriginalFileAndMarksItModified) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    int flips = 0;
    doc.onModifiedChanged += [&flips](Document&) {
        ++flips;
        return SyncReturn::Handled;
    };

    EXPECT_TRUE(doc.recover("C:/autosave/mine.txt", "C:/docs/mine.txt"));

    EXPECT_EQ(doc.content, "loaded:C:/autosave/mine.txt");
    EXPECT_EQ(doc.filePath(), "C:/docs/mine.txt");
    EXPECT_TRUE(doc.isModified());
    EXPECT_EQ(flips, 1);

    EXPECT_TRUE(doc.recover("C:/autosave/Untitled-1.txt", std::string()));
    EXPECT_FALSE(doc.hasFilePath()) << "an untitled document stays untitled";
    EXPECT_TRUE(doc.isModified());
}

TEST(Document, RecoverFailureLeavesPathAndModifiedUnchanged) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    ASSERT_TRUE(doc.load("C:/docs/other.txt"));
    doc.nextLoadShouldFail = true;

    EXPECT_FALSE(doc.recover("C:/autosave/mine.txt", "C:/docs/mine.txt"));

    EXPECT_EQ(doc.filePath(), "C:/docs/other.txt");
    EXPECT_FALSE(doc.isModified());
}

TEST(Document, OnModifiedChangedOnlyFiresWhenFlagActuallyFlips) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    int count = 0;
    doc.onModifiedChanged.add([&count](Document&) {
        ++count;
        return SyncReturn::Handled;
    });

    doc.markModified();
    doc.markModified();
    EXPECT_EQ(count, 1);
}

// ---------------------------------------------------------------------
// DocumentController
// ---------------------------------------------------------------------

TEST(DocumentController, AddDocumentRegistersAndActivatesIt) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto* doc = new FakeDocument();

    controller.addDocument(doc);

    ASSERT_EQ(controller.documents().size(), 1u);
    EXPECT_EQ(controller.documents()[0], doc);
    EXPECT_EQ(controller.activeDocument(), doc);
}

TEST(DocumentController, AddingSameDocumentTwiceIsNoOp) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto* doc = new FakeDocument();

    controller.addDocument(doc);
    controller.addDocument(doc);

    EXPECT_EQ(controller.documents().size(), 1u);
}

TEST(DocumentController, OpenDocumentAddsThenLoads) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto* doc = new FakeDocument();

    EXPECT_TRUE(controller.openDocument(doc, "C:/docs/a.txt"));

    EXPECT_EQ(controller.documents().size(), 1u);
    EXPECT_EQ(doc->filePath(), "C:/docs/a.txt");
}

TEST(DocumentController, OpenDocumentStillAddsDocumentEvenIfLoadFails) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto* doc = new FakeDocument();
    doc->nextLoadShouldFail = true;

    EXPECT_FALSE(controller.openDocument(doc, "C:/docs/missing.txt"));

    EXPECT_EQ(controller.documents().size(), 1u);
}

TEST(DocumentController, CloseDocumentRemovesAndDeletesIt) {
    g_fakeDocumentDestructorCount = 0;
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto* doc = new FakeDocument();
    controller.addDocument(doc);

    controller.closeDocument(doc);

    EXPECT_TRUE(controller.documents().empty());
    EXPECT_EQ(g_fakeDocumentDestructorCount, 1);
}

TEST(DocumentController, ClosingActiveDocumentMovesToLastRemaining) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto* a = new FakeDocument();
    auto* b = new FakeDocument();
    controller.addDocument(a);
    controller.addDocument(b);
    ASSERT_EQ(controller.activeDocument(), b);

    controller.closeDocument(b);

    EXPECT_EQ(controller.activeDocument(), a);
}

TEST(DocumentController, ClosingLastDocumentClearsActiveDocument) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto* doc = new FakeDocument();
    controller.addDocument(doc);

    controller.closeDocument(doc);

    EXPECT_EQ(controller.activeDocument(), nullptr);
}

TEST(DocumentController, ClosingInactiveDocumentLeavesActiveDocumentUnchanged) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto* a = new FakeDocument();
    auto* b = new FakeDocument();
    controller.addDocument(a);
    controller.addDocument(b);
    controller.setActiveDocument(a);

    controller.closeDocument(b);

    EXPECT_EQ(controller.activeDocument(), a);
}

TEST(DocumentController, EventsFireInOrder) {
    std::vector<std::string> log;
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    controller.onDocumentAdded.add([&log](DocumentController&, Document&) {
        log.push_back("added");
        return SyncReturn::Handled;
    });
    controller.onDocumentWillClose.add([&log](DocumentController&, Document&) {
        log.push_back("willClose");
        return SyncReturn::Handled;
    });
    controller.onActiveDocumentChanged.add([&log](DocumentController&) {
        log.push_back("activeChanged");
        return SyncReturn::Handled;
    });

    auto* doc = new FakeDocument();
    controller.addDocument(doc);
    controller.closeDocument(doc);

    EXPECT_EQ(log, (std::vector<std::string>{"added", "activeChanged", "willClose", "activeChanged"}));
}

TEST(DocumentController, DestructorDeletesRemainingDocumentsWithoutFiringEvents) {
    g_fakeDocumentDestructorCount = 0;
    bool willCloseFired = false;

    {
        TestOwner owner;
        auto& controller = *owner.make<DocumentController>();
        controller.onDocumentWillClose.add([&willCloseFired](DocumentController&, Document&) {
            willCloseFired = true;
            return SyncReturn::Handled;
        });
        controller.addDocument(new FakeDocument());
        controller.addDocument(new FakeDocument());
    }

    EXPECT_EQ(g_fakeDocumentDestructorCount, 2);
    EXPECT_FALSE(willCloseFired);
}

// ---------------------------------------------------------------------
// Document::reset() / backup-before-first-overwrite
// ---------------------------------------------------------------------

TEST(Document, ResetReturnsToUntitledUnmodifiedAndFiresModifiedChanged) {
    TestOwner owner;
    auto& doc = *owner.make<FakeDocument>();
    doc.load("C:/docs/a.txt");
    doc.markModified();
    int modifiedChangedCount = 0;
    doc.onModifiedChanged.add([&](Document&) { ++modifiedChangedCount; return SyncReturn::Handled; });

    doc.reset();

    EXPECT_FALSE(doc.hasFilePath());
    EXPECT_FALSE(doc.isModified());
    EXPECT_EQ(modifiedChangedCount, 1);
}

namespace {
// A Document whose writeToFile() really writes, so the .bak logic (which copies a real on-disk
// file) can be exercised end to end.
class RealFileDocument : public Document {
public:
    std::string content;
protected:
    bool readFromFile(const std::string&) override { return true; }
    bool writeToFile(const std::string& path) override {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << content;
        return static_cast<bool>(file);
    }
};

std::string readWholeFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

struct BackupFixture : ::testing::Test {
    std::string dir, path, bak;
    void SetUp() override {
        std::error_code ec;
        dir = (std::filesystem::temp_directory_path() / "DocumentBackupTest").string();
        std::filesystem::create_directories(dir, ec);
        path = (std::filesystem::path(dir) / "doc.txt").string();
        bak = path + ".bak";
        std::filesystem::remove(path, ec);
        std::filesystem::remove(bak, ec);
    }
    void TearDown() override {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        std::filesystem::remove(bak, ec);
        std::filesystem::remove(dir, ec);
    }
    void seed(const std::string& text) { std::ofstream(path, std::ios::binary) << text; }
};
}

TEST_F(BackupFixture, FirstSaveOverExistingFileKeepsTheOriginalAsBak) {
    seed("original // hand-written comment");
    TestOwner owner;
    auto& doc = *owner.make<RealFileDocument>();
    doc.content = "rewritten";

    ASSERT_TRUE(doc.save(path));

    EXPECT_EQ(readWholeFile(path), "rewritten");
    EXPECT_EQ(readWholeFile(bak), "original // hand-written comment");
}

TEST_F(BackupFixture, LaterSavesDoNotReplaceTheBackupWithOurOwnOutput) {
    seed("original");
    TestOwner owner;
    auto& doc = *owner.make<RealFileDocument>();
    doc.content = "v1";
    ASSERT_TRUE(doc.save(path));
    doc.content = "v2";
    ASSERT_TRUE(doc.save(path));

    EXPECT_EQ(readWholeFile(path), "v2");
    EXPECT_EQ(readWholeFile(bak), "original");
}

TEST_F(BackupFixture, ResetDoesNotForgetAlreadyBackedUpPaths) {
    seed("original");
    TestOwner owner;
    auto& doc = *owner.make<RealFileDocument>();
    doc.content = "v1";
    ASSERT_TRUE(doc.save(path));

    doc.reset();  // e.g. New, then the same file is opened and saved again
    doc.content = "v2";
    ASSERT_TRUE(doc.save(path));

    EXPECT_EQ(readWholeFile(bak), "original");
}

TEST_F(BackupFixture, SavingANewFileMakesNoBackup) {
    TestOwner owner;
    auto& doc = *owner.make<RealFileDocument>();
    doc.content = "brand new";
    ASSERT_TRUE(doc.save(path));

    EXPECT_FALSE(std::filesystem::exists(bak));
}

TEST_F(BackupFixture, BackupCanBeDisabled) {
    seed("original");
    TestOwner owner;
    auto& doc = *owner.make<RealFileDocument>();
    doc.setBackupBeforeFirstOverwrite(false);
    doc.content = "rewritten";
    ASSERT_TRUE(doc.save(path));

    EXPECT_FALSE(std::filesystem::exists(bak));
}

// ---------------------------------------------------------------------
// DocumentController::confirmDiscardChanges() / closeDocumentWithPrompt()
// ---------------------------------------------------------------------

TEST(DocumentController, ConfirmDiscardChangesNeverPromptsForAnUnmodifiedDocument) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto& doc = *owner.make<FakeDocument>();
    int prompts = 0;
    controller.setUnsavedChangesHandler([&](Document&) { ++prompts; return UnsavedChangesChoice::Cancel; });

    EXPECT_TRUE(controller.confirmDiscardChanges(doc));
    EXPECT_EQ(prompts, 0);
}

TEST(DocumentController, ConfirmDiscardChangesCancelKeepsEverythingAndReturnsFalse) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto& doc = *owner.make<FakeDocument>();
    doc.markModified();
    controller.setUnsavedChangesHandler([](Document&) { return UnsavedChangesChoice::Cancel; });

    EXPECT_FALSE(controller.confirmDiscardChanges(doc));
    EXPECT_TRUE(doc.isModified());
    EXPECT_EQ(doc.writeToFileCallCount, 0);
}

TEST(DocumentController, ConfirmDiscardChangesDiscardReturnsTrueWithoutSaving) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto& doc = *owner.make<FakeDocument>();
    doc.markModified();
    controller.setUnsavedChangesHandler([](Document&) { return UnsavedChangesChoice::Discard; });

    EXPECT_TRUE(controller.confirmDiscardChanges(doc));
    EXPECT_EQ(doc.writeToFileCallCount, 0);
}

TEST(DocumentController, ConfirmDiscardChangesSaveWritesToTheExistingPath) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto& doc = *owner.make<FakeDocument>();
    doc.load("C:/docs/a.txt");
    doc.markModified();
    controller.setUnsavedChangesHandler([](Document&) { return UnsavedChangesChoice::Save; });

    EXPECT_TRUE(controller.confirmDiscardChanges(doc));
    EXPECT_EQ(doc.writeToFileCallCount, 1);
    EXPECT_FALSE(doc.isModified());
}

TEST(DocumentController, ConfirmDiscardChangesSaveOfAnUntitledDocumentAsksForAPath) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto& doc = *owner.make<FakeDocument>();
    doc.markModified();
    controller.setUnsavedChangesHandler([](Document&) { return UnsavedChangesChoice::Save; });
    controller.setSavePathProvider([](Document&) { return std::string("C:/docs/new.txt"); });

    EXPECT_TRUE(controller.confirmDiscardChanges(doc));
    EXPECT_EQ(doc.filePath(), "C:/docs/new.txt");
    EXPECT_FALSE(doc.isModified());
}

TEST(DocumentController, ConfirmDiscardChangesCancelledSaveAsAbortsWithoutSaving) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto& doc = *owner.make<FakeDocument>();
    doc.markModified();
    controller.setUnsavedChangesHandler([](Document&) { return UnsavedChangesChoice::Save; });
    controller.setSavePathProvider([](Document&) { return std::string(); });

    EXPECT_FALSE(controller.confirmDiscardChanges(doc));
    EXPECT_EQ(doc.writeToFileCallCount, 0);
    EXPECT_TRUE(doc.isModified());
}

TEST(DocumentController, ConfirmDiscardChangesFailedSaveDoesNotAllowProceeding) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    auto& doc = *owner.make<FakeDocument>();
    doc.load("C:/docs/a.txt");
    doc.markModified();
    doc.nextSaveShouldFail = true;
    controller.setErrorHandler([](const std::string&) {});  // the default would pop a message box
    controller.setUnsavedChangesHandler([](Document&) { return UnsavedChangesChoice::Save; });

    EXPECT_FALSE(controller.confirmDiscardChanges(doc));
    EXPECT_TRUE(doc.isModified());
}

TEST(DocumentController, CloseDocumentWithPromptClosesOnlyWhenAllowed) {
    TestOwner owner;
    auto& controller = *owner.make<DocumentController>();
    g_fakeDocumentDestructorCount = 0;
    auto* doc = new FakeDocument();
    controller.addDocument(doc);
    doc->markModified();

    controller.setUnsavedChangesHandler([](Document&) { return UnsavedChangesChoice::Cancel; });
    EXPECT_FALSE(controller.closeDocumentWithPrompt(doc));
    EXPECT_EQ(controller.documents().size(), 1u);

    controller.setUnsavedChangesHandler([](Document&) { return UnsavedChangesChoice::Discard; });
    EXPECT_TRUE(controller.closeDocumentWithPrompt(doc));
    EXPECT_TRUE(controller.documents().empty());
    EXPECT_EQ(g_fakeDocumentDestructorCount, 1);
}

// ---- File commands (saveDocument / saveDocumentAs / openInto / newInto) -------------------------

namespace {
// A controller whose pickers and error reporting are canned, so the commands run without any UI.
class ScriptedController : public DocumentController {
public:
    std::string savePath;
    std::string openPath;
    std::vector<std::string> errors;
    UnsavedChangesChoice choice = UnsavedChangesChoice::Cancel;

protected:
    UnsavedChangesChoice askUnsavedChanges(Document&) override { return choice; }
    std::string chooseSavePath(Document&) override { return savePath; }
    std::string chooseOpenPath() override { return openPath; }
    void reportError(const std::string& message) override { errors.push_back(message); }
};
}  // namespace

TEST(DocumentController, SaveGoesToSaveAsWhenThereIsNoPath) {
    TestOwner owner;
    auto& controller = *owner.make<ScriptedController>();
    auto& doc = *owner.make<FakeDocument>();
    controller.savePath = "a.txt";
    EXPECT_TRUE(controller.saveDocument(doc));
    EXPECT_EQ(doc.filePath(), "a.txt");
    EXPECT_EQ(doc.writeToFileCallCount, 1);

    controller.savePath.clear();  // a second Save must not ask again
    EXPECT_TRUE(controller.saveDocument(doc));
    EXPECT_EQ(doc.writeToFileCallCount, 2);
}

TEST(DocumentController, SaveAsCancelledOrFailedReturnsFalse) {
    TestOwner owner;
    auto& controller = *owner.make<ScriptedController>();
    auto& doc = *owner.make<FakeDocument>();
    EXPECT_FALSE(controller.saveDocumentAs(doc));  // picker cancelled
    EXPECT_EQ(doc.writeToFileCallCount, 0);
    EXPECT_TRUE(controller.errors.empty());

    controller.savePath = "b.txt";
    doc.nextSaveShouldFail = true;
    EXPECT_FALSE(controller.saveDocumentAs(doc));
    ASSERT_EQ(controller.errors.size(), 1u);
    EXPECT_NE(controller.errors[0].find("b.txt"), std::string::npos);
}

TEST(DocumentController, OpenIntoAsksFirstThenLoads) {
    TestOwner owner;
    auto& controller = *owner.make<ScriptedController>();
    auto& doc = *owner.make<FakeDocument>();
    doc.markModified();
    controller.choice = UnsavedChangesChoice::Cancel;
    controller.openPath = "c.txt";
    EXPECT_FALSE(controller.openInto(doc));
    EXPECT_EQ(doc.readFromFileCallCount, 0);

    controller.choice = UnsavedChangesChoice::Discard;
    EXPECT_TRUE(controller.openInto(doc));
    EXPECT_EQ(doc.content, "loaded:c.txt");
    EXPECT_FALSE(doc.isModified());

    EXPECT_TRUE(controller.openInto(doc, "d.txt"));  // explicit path skips the picker
    EXPECT_EQ(doc.content, "loaded:d.txt");

    controller.openPath.clear();
    EXPECT_FALSE(controller.openInto(doc));  // picker cancelled
}

TEST(DocumentController, OpenIntoReportsALoadFailure) {
    TestOwner owner;
    auto& controller = *owner.make<ScriptedController>();
    auto& doc = *owner.make<FakeDocument>();
    doc.nextLoadShouldFail = true;
    EXPECT_FALSE(controller.openInto(doc, "bad.txt"));
    ASSERT_EQ(controller.errors.size(), 1u);
    EXPECT_NE(controller.errors[0].find("bad.txt"), std::string::npos);
}

TEST(DocumentController, NewIntoClearsAndResetsOnlyWhenAllowed) {
    TestOwner owner;
    auto& controller = *owner.make<ScriptedController>();
    auto& doc = *owner.make<FakeDocument>();
    doc.markModified();
    int cleared = 0;
    controller.choice = UnsavedChangesChoice::Cancel;
    EXPECT_FALSE(controller.newInto(doc, [&] { ++cleared; }));
    EXPECT_EQ(cleared, 0);
    EXPECT_TRUE(doc.isModified());

    controller.choice = UnsavedChangesChoice::Discard;
    EXPECT_TRUE(controller.newInto(doc, [&] { ++cleared; }));
    EXPECT_EQ(cleared, 1);
    EXPECT_FALSE(doc.isModified());
    EXPECT_FALSE(doc.hasFilePath());
}
