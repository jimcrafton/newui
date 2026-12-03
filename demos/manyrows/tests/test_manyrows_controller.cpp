#include "manyrowscontroller.h"

#include <newui/application.h>
#include <newui/frame.h>
#include <newui/rootview.h>
#include <newui/runloop.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <string>

using namespace manyrows;

namespace {
    std::string writeBigCsv(std::size_t rows) {
        const std::string path = (std::filesystem::temp_directory_path() / "manyrows_controller_big.csv").string();
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << "id,name,score\n";
        for (std::size_t r = 0; r < rows; ++r) {
            file << r << ",row " << r << "," << (r % 97) << ".5\n";
        }
        return path;
    }

    // Runs `body` inside the run loop (the load's progress timer needs it running), then ends the loop.
    void inRunLoop(const std::function<void()>& body) {
        newui::RunLoop& loop = newui::RunLoop::current();
        loop.post([&loop, &body]() {
            body();
            loop.quit();
        });
        loop.run();
    }

    // A frame's root view owning the table, its document and the controller, as the app's window has them.
    struct Files {
        newui::Frame* frame = newui::Application::instance().createFrame<newui::Frame>();
        ManyRowsModel* model = frame->rootView().createOwned<ManyRowsModel>(0);
        ManyRowsDocument* document = frame->rootView().createOwned<ManyRowsDocument>(*model);
        ManyRowsController* controller = frame->rootView().createOwned<ManyRowsController>(*document, *frame);

        Files() { controller->setErrorReporter([](const std::string&) {}); }
        ~Files() { frame->free(); }
    };
}

TEST(ManyRowsController, FreedWhileLoadingItStopsTheWorkerAndFreesItsStagingTable) {
    const std::string path = writeBigCsv(400000);
    Files files;
    bool stagingFreed = false;
    inRunLoop([&]() {
        ASSERT_TRUE(files.controller->open(path));
        ASSERT_TRUE(files.controller->isLoading());
        ASSERT_EQ(files.controller->componentCount(), 1u);   // the staging table the worker fills
        files.controller->components().front()->onFreeing() += [&stagingFreed](newui::Component&) {
            stagingFreed = true;
            return newui::SyncReturn::Handled;
        };
        files.controller->free();
        files.controller = nullptr;
    });
    EXPECT_TRUE(stagingFreed);
    EXPECT_EQ(files.model->rowCount(), 0u);   // the table on screen never saw the half-read file
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

TEST(ManyRowsController, CancellingALoadFreesItsStagingTable) {
    const std::string path = writeBigCsv(400000);
    Files files;
    inRunLoop([&]() {
        ASSERT_TRUE(files.controller->open(path));
        ASSERT_EQ(files.controller->componentCount(), 1u);
        files.controller->cancelBusy();
        EXPECT_FALSE(files.controller->isBusy());
        EXPECT_EQ(files.controller->componentCount(), 0u);
    });
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}
