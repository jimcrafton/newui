#include "newui/bundle.h"
#include "newui/win32/winheaders.h"
#include "newui/animation.h"
#include "newui/application.h"
#include "newui/controls.h"
#include "newui/dialogs.h"
#include "newui/frame.h"
#include "newui/layout.h"
#include "newui/menus.h"
#include "newui/property.h"
#include "newui/rootview.h"
#include "newui/rootviewproxy.h"
#include "newui/subview.h"
#include "newui/svgimage.h"
#include "newui/view.h"
#include "newui/viewstyle.h"

#include <gtest/gtest.h>

#include <fstream>
#include <memory>
#include <typeindex>

#include "testowner.h"
#include "watched.h"

// Bundle::resourcesDir() won't already exist under a fresh build's output
// directory - tests that need an on-disk resource create/remove it
// themselves, mirroring the explicit new/delete cleanup discipline
// test_layout.cpp uses for heap objects, just for the filesystem instead.

TEST(Bundle, ExecutableDirAndResourcesDirAreSane) {
    const newui::Bundle& bundle = newui::Bundle::instance();

    EXPECT_FALSE(bundle.executableDir().empty());
    EXPECT_EQ(bundle.resourcesDir(), bundle.executableDir() + "/Resources");
}

// Bundle is a shared singleton - every test here that calls
// setExecutableDirOverride() must restore the value it had before
// returning, or every later test in this binary (most of which rely on
// resourcesDir() pointing at the real build output) breaks.
TEST(Bundle, ExecutableDirOverrideChangesResourcesDirToo) {
    newui::Bundle& bundle = newui::Bundle::instance();
    const std::string realExecutableDir = bundle.executableDir();

    bundle.setExecutableDirOverride("C:\\SomeOverriddenRoot");
    EXPECT_EQ(bundle.executableDir(), "C:\\SomeOverriddenRoot");
    EXPECT_EQ(bundle.resourcesDir(), "C:\\SomeOverriddenRoot/Resources");

    bundle.setExecutableDirOverride(realExecutableDir);
    EXPECT_EQ(bundle.executableDir(), realExecutableDir);
}

TEST(Bundle, ExecutableDirOverrideAffectsResourcePathResolution) {
    newui::Bundle& bundle = newui::Bundle::instance();
    const std::string realExecutableDir = bundle.executableDir();

    char tempPathBuf[MAX_PATH]{};
    ::GetTempPathA(MAX_PATH, tempPathBuf);
    const std::string overrideRoot = std::string(tempPathBuf) + "BundleOverrideTest";
    const std::string overrideResources = overrideRoot + "\\Resources";
    ::CreateDirectoryA(overrideRoot.c_str(), nullptr);
    ::CreateDirectoryA(overrideResources.c_str(), nullptr);

    const std::string filePath = overrideResources + "\\overrideProbe.txt";
    {
        std::ofstream file(filePath, std::ios::binary);
        file << "hello from override root";
    }

    bundle.setExecutableDirOverride(overrideRoot);
    EXPECT_EQ(bundle.loadTextFile("overrideProbe.txt"), "hello from override root");

    bundle.setExecutableDirOverride(realExecutableDir);
    EXPECT_EQ(bundle.executableDir(), realExecutableDir);
    EXPECT_TRUE(bundle.loadTextFile("overrideProbe.txt").empty());  // no longer resolves once restored

    ::DeleteFileA(filePath.c_str());
    ::RemoveDirectoryA(overrideResources.c_str());
    ::RemoveDirectoryA(overrideRoot.c_str());
}

TEST(Bundle, ResourcePathReturnsEmptyForMissingFile) {
    EXPECT_TRUE(newui::Bundle::instance().resourcePath("NoSuchFile.txt").empty());
}

TEST(Bundle, LoadImageFailsForMissingFile) {
    BLImage image;
    EXPECT_FALSE(newui::Bundle::instance().loadImage("NoSuchImage.png", image));
}

TEST(Bundle, LoadImageRasterizesAnSvgResourceAtTheFixedDefaultSize) {
    newui::Bundle& bundle = newui::Bundle::instance();
    ::CreateDirectoryA(bundle.resourcesDir().c_str(), nullptr);

    const std::string filePath = bundle.resourcesDir() + "\\test.svg";
    {
        // Same tiny opaque-red-rect SVG as test_graphics.cpp's own
        // WriteTestSVG() - only cares that ".svg" routes through
        // renderSvgFile() at all, not real-world rendering fidelity.
        std::ofstream file(filePath, std::ios::binary);
        file << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\">"
                "<rect width=\"10\" height=\"10\" fill=\"#ff0000\"/></svg>";
    }

    BLImage image;
    ASSERT_TRUE(bundle.loadImage("test.svg", image));
    EXPECT_EQ(image.size().w, newui::kDefaultSvgRasterSize);
    EXPECT_EQ(image.size().h, newui::kDefaultSvgRasterSize);

    ::DeleteFileA(filePath.c_str());
    ::RemoveDirectoryA(bundle.resourcesDir().c_str());
}

TEST(Bundle, LoadImageWithExplicitSizeRasterizesAnSvgAtThatSizeInstead) {
    newui::Bundle& bundle = newui::Bundle::instance();
    ::CreateDirectoryA(bundle.resourcesDir().c_str(), nullptr);

    const std::string filePath = bundle.resourcesDir() + "\\sizedTest.svg";
    {
        std::ofstream file(filePath, std::ios::binary);
        file << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\">"
                "<rect width=\"10\" height=\"10\" fill=\"#ff0000\"/></svg>";
    }

    BLImage image;
    ASSERT_TRUE(bundle.loadImage("sizedTest.svg", image, 15, 15));
    EXPECT_EQ(image.size().w, 15);
    EXPECT_EQ(image.size().h, 15);

    ::DeleteFileA(filePath.c_str());
    ::RemoveDirectoryA(bundle.resourcesDir().c_str());
}

TEST(Bundle, LoadCachedImageReturnsTheSameContentOnASecondCall) {
    newui::Bundle& bundle = newui::Bundle::instance();
    ::CreateDirectoryA(bundle.resourcesDir().c_str(), nullptr);

    const std::string filePath = bundle.resourcesDir() + "\\cachedTest.svg";
    {
        std::ofstream file(filePath, std::ios::binary);
        file << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\">"
                "<rect width=\"10\" height=\"10\" fill=\"#ff0000\"/></svg>";
    }

    BLImage first;
    ASSERT_TRUE(bundle.loadCachedImage("cachedTest.svg", first, 12, 12));
    EXPECT_EQ(first.size().w, 12);

    // Delete the file on disk - a genuinely fresh loadImage() call would
    // now fail, so a second loadCachedImage() succeeding at all proves
    // this came from the cache, not a re-read.
    ::DeleteFileA(filePath.c_str());

    BLImage second;
    ASSERT_TRUE(bundle.loadCachedImage("cachedTest.svg", second, 12, 12));
    EXPECT_EQ(second.size().w, 12);
    EXPECT_EQ(second.size().h, 12);

    ::RemoveDirectoryA(bundle.resourcesDir().c_str());
}

TEST(Bundle, LoadCachedImageWithADifferentSizeIsNotServedFromTheSmallerCacheEntry) {
    newui::Bundle& bundle = newui::Bundle::instance();
    ::CreateDirectoryA(bundle.resourcesDir().c_str(), nullptr);

    const std::string filePath = bundle.resourcesDir() + "\\multiSizeTest.svg";
    {
        std::ofstream file(filePath, std::ios::binary);
        file << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\">"
                "<rect width=\"10\" height=\"10\" fill=\"#ff0000\"/></svg>";
    }

    BLImage smallImage;
    ASSERT_TRUE(bundle.loadCachedImage("multiSizeTest.svg", smallImage, 12, 12));
    BLImage largeImage;
    ASSERT_TRUE(bundle.loadCachedImage("multiSizeTest.svg", largeImage, 24, 24));

    EXPECT_EQ(smallImage.size().w, 12);
    EXPECT_EQ(largeImage.size().w, 24);

    ::DeleteFileA(filePath.c_str());
    ::RemoveDirectoryA(bundle.resourcesDir().c_str());
}

TEST(Bundle, LoadCachedImageDrawsCurrentColorInTheColorAsked) {
    newui::Bundle& bundle = newui::Bundle::instance();
    ::CreateDirectoryA(bundle.resourcesDir().c_str(), nullptr);
    const std::string filePath = bundle.resourcesDir() + "\\currentColorTest.svg";
    {
        std::ofstream file(filePath, std::ios::binary);
        file << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\">"
                "<rect width=\"10\" height=\"10\" fill=\"currentColor\"/></svg>";
    }
    const auto middle = [&bundle](BLRgba32 color) {
        BLImage image;
        EXPECT_TRUE(bundle.loadCachedImage("currentColorTest.svg", image, 12, 12, color));
        BLImageData data{};
        EXPECT_EQ(image.get_data(&data), BL_SUCCESS);
        return static_cast<const std::uint32_t*>(data.pixel_data)[6 * (data.stride / 4) + 6];
    };
    EXPECT_EQ(middle(BLRgba32(0xF0, 0xE0, 0xD0)), 0xFFF0E0D0u);
    EXPECT_EQ(middle(BLRgba32(0x10, 0x20, 0x30)), 0xFF102030u) << "cached per color";

    ::DeleteFileA(filePath.c_str());
    ::RemoveDirectoryA(bundle.resourcesDir().c_str());
}

TEST(Bundle, LoadCachedImageFailsForMissingFileWithoutCachingTheFailure) {
    BLImage image;
    EXPECT_FALSE(newui::Bundle::instance().loadCachedImage("NoSuchCachedImage.svg", image));
}

TEST(Bundle, ResourcePathAndLoadTextFileFindAnOnDiskResource) {
    const newui::Bundle& bundle = newui::Bundle::instance();

    const std::string uisDir = bundle.resourcesDir() + "\\UIs";
    ::CreateDirectoryA(bundle.resourcesDir().c_str(), nullptr);
    ::CreateDirectoryA(uisDir.c_str(), nullptr);

    const std::string filePath = uisDir + "\\test.json5";
    {
        std::ofstream file(filePath, std::ios::binary);
        file << "{ name: \"test\" }";
    }

    EXPECT_FALSE(newui::Bundle::instance().resourcePath("UIs\\test.json5").empty());
    EXPECT_EQ(newui::Bundle::instance().loadTextFile("UIs\\test.json5"), "{ name: \"test\" }");

    ::DeleteFileA(filePath.c_str());
    ::RemoveDirectoryA(uisDir.c_str());
    ::RemoveDirectoryA(bundle.resourcesDir().c_str());
}

namespace {

    // Shared by the loadFrame()/loadDialog()/loadRootView()/loadView()
    // tests below - writes relativeName + ".newui" directly under
    // resourcesDir() (Bundle::loadFrame()/loadRootView()/loadView() all
    // resolve "<name>.newui" there, no subdirectory), creating
    // resourcesDir() itself first since a fresh build output won't
    // already have it (see this file's own header comment).
    class NewuiFileFixture : public ::testing::Test {
    protected:
        void SetUp() override {
            ::CreateDirectoryA(newui::Bundle::instance().resourcesDir().c_str(), nullptr);
        }

        void writeFile(const std::string& relativeName, const std::string& contents) {
            const std::string path = newui::Bundle::instance().resourcesDir() + "\\" + relativeName + ".newui";
            std::ofstream file(path, std::ios::binary);
            file << contents;
            writtenPaths_.push_back(path);
        }

        // Registers "<relativeName>.newui" for TearDown() cleanup without
        // writing it - for the writeFrame()/writeView() tests below, which
        // create the file themselves (via Bundle) rather than through
        // writeFile() above.
        void trackFile(const std::string& relativeName) {
            writtenPaths_.push_back(newui::Bundle::instance().resourcesDir() + "\\" + relativeName + ".newui");
        }

        void TearDown() override {
            for (const std::string& path : writtenPaths_) {
                ::DeleteFileA(path.c_str());
            }
            ::RemoveDirectoryA(newui::Bundle::instance().resourcesDir().c_str());
        }

    private:
        std::vector<std::string> writtenPaths_;
    };

}

TEST_F(NewuiFileFixture, LoadFrameAppliesTitleAndRebuildsRootViewChildren) {
    writeFile("BundleTestFrame1", R"({
        type: "Frame",
        title: "Loaded Title",
        name: "BundleTestFrame1",
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "child1" },
            ],
        },
    })");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleTestFrame1");

    EXPECT_TRUE(newui::Bundle::instance().loadFrame(frame));

    EXPECT_EQ(frame.getTitle(), "Loaded Title");
    ASSERT_EQ(frame.rootView().childViews().size(), 1u);
    EXPECT_EQ(frame.rootView().childViews()[0]->name(), "child1");
}

TEST_F(NewuiFileFixture, LoadFrameAppliesBoundsAndVisibleOntoRebuiltChildren) {
    writeFile("BundleTestFrame1b", R"({
        type: "Frame",
        title: "Loaded Title",
        name: "BundleTestFrame1b",
        rootView: {
            type: "RootView",
            bounds: { type: "Rect", pos: { type: "Point", x: 0, y: 0 }, size: { type: "Size", width: 464, height: 221 } },
            childViews: [
                { type: "SubView",
                  bounds: { type: "Rect", pos: { type: "Point", x: 16, y: 16 }, size: { type: "Size", width: 432, height: 24 } },
                  visible: true, name: "child1" },
            ],
        },
    })");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleTestFrame1b");

    ASSERT_TRUE(newui::Bundle::instance().loadFrame(frame));

    ASSERT_EQ(frame.rootView().childViews().size(), 1u);
    newui::SubView* child = frame.rootView().childViews()[0];
    EXPECT_TRUE(child->isVisible());
    EXPECT_FLOAT_EQ(child->bounds().pos().x, 16.0f);
    EXPECT_FLOAT_EQ(child->bounds().pos().y, 16.0f);
    EXPECT_FLOAT_EQ(child->bounds().size().width, 432.0f);
    EXPECT_FLOAT_EQ(child->bounds().size().height, 24.0f);
}

// Real, reproduced bug (HANDOFF.md's entry on making View::layout()/
// style() genuinely reflected properties): a saved document that
// predates "style"/"layout" becoming reflected (or was hand-written
// without them) has no "style" key at all for a freshly-reconstructed
// child - TypedClass<T>::read()'s own fallback (no resolved-subclass
// "type" tag found under a missing key, fall back to ValueT's own Class)
// used to unconditionally createInstance() a *blank* ViewStyle and
// overwrite whatever real style the child's own C++ constructor had
// already set up (e.g. Button's real ButtonStyle) - accidentally
// harmless only while ViewStyle itself had no registered zero-arg
// constructor (createInstance() silently failed, leaving the real style
// alone by luck, not by design). Real crash this caused live:
// Button::paint() reading a field ButtonStyle has but base ViewStyle
// doesn't, off the just-substituted blank object.
TEST_F(NewuiFileFixture, LoadFrameLeavesAFreshChildsOwnConstructorSetStyleAloneWhenTheDocumentHasNone) {
    writeFile("BundleTestFrameNoStyle", R"({
        type: "Frame",
        name: "BundleTestFrameNoStyle",
        rootView: {
            type: "RootView",
            childViews: [
                { type: "Button", name: "plainButton" },
            ],
        },
    })");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleTestFrameNoStyle");

    ASSERT_TRUE(newui::Bundle::instance().loadFrame(frame));

    ASSERT_EQ(frame.rootView().childViews().size(), 1u);
    newui::SubView* button = frame.rootView().childViews()[0];
    // Button::Button() (controls.cpp) sets up a real ThemedButtonStyle -
    // typeid(), not dynamic_cast<ButtonStyle*>, since ThemedButtonStyle
    // isn't a ButtonStyle subclass at all (a separate ThemedViewStyle-
    // derived branch) - the point here is just "not the blank base
    // ViewStyle a wrongly-reconstructed style would be".
    EXPECT_NE(std::type_index(typeid(button->style())), std::type_index(typeid(newui::ViewStyle)));
}

// Closes the type-safety gap TypedPropertyCollection::readAndAddItem()'s
// position-based reuse (bug #4 above) left open: reusing a childViews
// slot by INDEX alone is only safe if the saved element is still the SAME
// type as what's already living there. Reloading the same live Frame a
// second time, with the document now naming a different type at the same
// childViews[0] position, must not read Button-shaped data into the
// still-live SubView (or vice versa) - ClassReader::peekElementType()
// (a side-effect-free peek at the array element's "type" tag) lets
// readAndAddItem() detect the mismatch and remove+destroy the stale
// element before constructing a fresh, correctly-typed replacement.
TEST_F(NewuiFileFixture, LoadFrameReplacesAChildWhoseTypeChangedAtTheSamePosition) {
    writeFile("BundleTestFrameTypeSwap", R"({
        type: "Frame",
        name: "BundleTestFrameTypeSwap",
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "child1" },
            ],
        },
    })");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleTestFrameTypeSwap");

    ASSERT_TRUE(newui::Bundle::instance().loadFrame(frame));
    ASSERT_EQ(frame.rootView().childViews().size(), 1u);
    ASSERT_EQ(std::type_index(typeid(*frame.rootView().childViews()[0])), std::type_index(typeid(newui::SubView)));
    Watched<newui::SubView> stale(frame.rootView().childViews()[0]);

    writeFile("BundleTestFrameTypeSwap", R"({
        type: "Frame",
        name: "BundleTestFrameTypeSwap",
        rootView: {
            type: "RootView",
            childViews: [
                { type: "Button", name: "child1Button" },
            ],
        },
    })");

    ASSERT_TRUE(newui::Bundle::instance().loadFrame(frame));

    ASSERT_EQ(frame.rootView().childViews().size(), 1u);
    newui::SubView* replaced = frame.rootView().childViews()[0];
    EXPECT_EQ(std::type_index(typeid(*replaced)), std::type_index(typeid(newui::Button)));
    EXPECT_EQ(replaced->name(), "child1Button");
    EXPECT_FALSE(stale);
}

TEST_F(NewuiFileFixture, LoadFrameFailsWithNoNameSet) {
    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    EXPECT_FALSE(newui::Bundle::instance().loadFrame(frame));
}

TEST_F(NewuiFileFixture, LoadFrameFailsForMissingFile) {
    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("NoSuchBundleTestFrame");
    EXPECT_FALSE(newui::Bundle::instance().loadFrame(frame));
}

TEST_F(NewuiFileFixture, LoadDialogDelegatesToUnderlyingFrame) {
    writeFile("BundleTestFrame2", R"({
        type: "Frame",
        title: "Dialog Title",
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "dialogChild" },
            ],
        },
    })");

    TestOwner owner;
    auto& dialog = *owner.make<newui::Dialog>();
    dialog.setName("BundleTestFrame2");

    EXPECT_TRUE(newui::Bundle::instance().loadDialog(dialog));

    EXPECT_EQ(dialog.getTitle(), "Dialog Title");
    ASSERT_EQ(dialog.rootView().childViews().size(), 1u);
    EXPECT_EQ(dialog.rootView().childViews()[0]->name(), "dialogChild");
}

TEST_F(NewuiFileFixture, LoadRootViewOnlyTouchesRootViewNotFramesOwnProperties) {
    writeFile("BundleTestFrame3", R"({
        type: "Frame",
        title: "Should Not Apply",
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "onlyChild" },
            ],
        },
    })");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleTestFrame3");
    frame.setTitle("Original Title");

    EXPECT_TRUE(newui::Bundle::instance().loadRootView(frame.rootView()));

    EXPECT_EQ(frame.getTitle(), "Original Title");  // untouched - loadRootView() never reads Frame's own properties
    ASSERT_EQ(frame.rootView().childViews().size(), 1u);
    EXPECT_EQ(frame.rootView().childViews()[0]->name(), "onlyChild");
}

// Frame-less overload - for a standalone RootView (see RootView's
// Frame-less constructor), which has no Frame to pull the bundle name
// from, so the caller supplies it explicitly instead.
TEST_F(NewuiFileFixture, LoadRootViewWithExplicitBundleNameWorksWithNoFrame) {
    writeFile("BundleTestFrameless", R"({
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "onlyChild" },
            ],
        },
    })");

    TestOwner owner;
    auto& root = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    ASSERT_EQ(root.getFrame(), nullptr);

    EXPECT_TRUE(newui::Bundle::instance().loadRootView(root, "BundleTestFrameless"));

    ASSERT_EQ(root.childViews().size(), 1u);
    EXPECT_EQ(root.childViews()[0]->name(), "onlyChild");
}

TEST_F(NewuiFileFixture, LoadRootViewWithExplicitBundleNameFailsWhenNameIsEmpty) {
    TestOwner owner;
    auto& root = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");

    EXPECT_FALSE(newui::Bundle::instance().loadRootView(root, ""));
}

// loadRootView()/writeRootView() are templated (Bundle::loadRootView<T>()/
// writeRootView<T>()) specifically so a registered proxy class (Class::
// proxy()/proxyFor()) can be loaded/written the same way a real RootView
// is - RootViewProxy (newui/rootviewproxy.h) can't be loaded as a real
// RootView& at all (unrelated, non-inheriting types - see its own class
// comment), so this is the real, only way DesignerEditor (cpp_codetools)
// can load a document into one.
TEST_F(NewuiFileFixture, LoadRootViewIntoARegisteredProxyTypeAlsoWorks) {
    writeFile("BundleTestProxyLoad", R"({
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "onlyChild" },
            ],
        },
    })");

    TestOwner owner;
    auto& proxy = *owner.make<newui::RootViewProxy>();
    EXPECT_TRUE(newui::Bundle::instance().loadRootView(proxy, "BundleTestProxyLoad"));

    ASSERT_EQ(proxy.childViews().size(), 1u);
    EXPECT_EQ(proxy.childViews()[0]->name(), "onlyChild");
}

TEST_F(NewuiFileFixture, LoadRootViewWithDesignModePropagatesDesignTimeOntoFreshChildren) {
    writeFile("BundleTestProxyDesignMode", R"({
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "onlyChild" },
            ],
        },
    })");

    TestOwner owner;
    auto& proxy = *owner.make<newui::RootViewProxy>();
    ASSERT_TRUE(newui::Bundle::instance().loadRootView(proxy, "BundleTestProxyDesignMode", /*designMode=*/true));

    ASSERT_EQ(proxy.childViews().size(), 1u);
    EXPECT_TRUE(proxy.childViews()[0]->isDesignTime());
}

TEST_F(NewuiFileFixture, LoadRootViewWithoutDesignModeLeavesFreshChildrenNotDesignTime) {
    writeFile("BundleTestProxyNoDesignMode", R"({
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "onlyChild" },
            ],
        },
    })");

    TestOwner owner;
    auto& proxy = *owner.make<newui::RootViewProxy>();
    ASSERT_TRUE(newui::Bundle::instance().loadRootView(proxy, "BundleTestProxyNoDesignMode"));  // designMode defaults false

    ASSERT_EQ(proxy.childViews().size(), 1u);
    EXPECT_FALSE(proxy.childViews()[0]->isDesignTime());
}

TEST_F(NewuiFileFixture, WriteRootViewFromAProxyWithDesignModeWritesTheRealClassName) {
    trackFile("BundleTestProxyWriteDesignMode");

    TestOwner owner;
    auto& proxy = *owner.make<newui::RootViewProxy>();
    ASSERT_TRUE(newui::Bundle::instance().writeRootView(proxy, "BundleTestProxyWriteDesignMode", /*designMode=*/true));

    // A real running app's own loadRootView(RootView&, name) never actually
    // consults this "type" tag (readNested() always trusts its own static
    // T - see its own comment, reflectionio.h), so this is really about
    // the saved file being human-legible/consistent, not correctness of
    // any real load path - still worth locking down explicitly.
    std::string written = newui::Bundle::instance().loadTextFile("BundleTestProxyWriteDesignMode.newui");
    EXPECT_NE(written.find("RootView"), std::string::npos);
    EXPECT_EQ(written.find("RootViewProxy"), std::string::npos);
}

TEST_F(NewuiFileFixture, WriteRootViewFromAProxyWithoutDesignModeWritesItsOwnClassName) {
    trackFile("BundleTestProxyWriteNoDesignMode");

    TestOwner owner;
    auto& proxy = *owner.make<newui::RootViewProxy>();
    ASSERT_TRUE(newui::Bundle::instance().writeRootView(proxy, "BundleTestProxyWriteNoDesignMode"));  // designMode defaults false

    std::string written = newui::Bundle::instance().loadTextFile("BundleTestProxyWriteNoDesignMode.newui");
    EXPECT_NE(written.find("RootViewProxy"), std::string::npos);
}

TEST_F(NewuiFileFixture, LoadViewConstructsAFreshInstanceWithChildren) {
    writeFile("BundleTestPanel", R"({
        type: "SubView",
        name: "panel",
        childViews: [
            { type: "SubView", name: "panelChild" },
        ],
    })");

    newui::View* view = newui::Bundle::instance().loadView("BundleTestPanel");
    ASSERT_NE(view, nullptr);

    EXPECT_EQ(view->name(), "panel");
    ASSERT_EQ(view->childViews().size(), 1u);
    EXPECT_EQ(view->childViews()[0]->name(), "panelChild");

    view->destroy();
    delete view;
}

TEST_F(NewuiFileFixture, LoadViewReturnsNullForMissingFile) {
    EXPECT_EQ(newui::Bundle::instance().loadView("NoSuchBundleTestPanel"), nullptr);
}

TEST_F(NewuiFileFixture, WriteFrameRoundTripsTitleAndRootViewChildren) {
    trackFile("BundleWriteFrame1");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleWriteFrame1");
    frame.setTitle("Written Title");
    frame.setBounds(newui::Rect(10, 20, 300, 200));

    newui::SubView* child = new newui::SubView();
    child->setName("writtenChild");
    frame.rootView().addChild(child);

    ASSERT_TRUE(newui::Bundle::instance().writeFrame(frame));

    auto& reloaded = *owner.make<newui::Frame>();
    reloaded.setName("BundleWriteFrame1");
    ASSERT_TRUE(newui::Bundle::instance().loadFrame(reloaded));

    EXPECT_EQ(reloaded.getTitle(), "Written Title");
    EXPECT_EQ(reloaded.getBounds(), newui::Rect(10, 20, 300, 200));
    ASSERT_EQ(reloaded.rootView().childViews().size(), 1u);
    EXPECT_EQ(reloaded.rootView().childViews()[0]->name(), "writtenChild");
}

TEST_F(NewuiFileFixture, WriteFrameFailsWithNoNameSet) {
    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    EXPECT_FALSE(newui::Bundle::instance().writeFrame(frame));
}

TEST_F(NewuiFileFixture, WriteRootViewRoundTripsChildrenWithNoExistingFile) {
    trackFile("BundleWriteRootViewFresh");

    TestOwner owner;
    auto& root = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    newui::SubView* child = new newui::SubView();
    child->setName("writtenChild");
    root.addChild(child);

    ASSERT_TRUE(newui::Bundle::instance().writeRootView(root, "BundleWriteRootViewFresh"));

    auto& reloaded = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    ASSERT_TRUE(newui::Bundle::instance().loadRootView(reloaded, "BundleWriteRootViewFresh"));
    ASSERT_EQ(reloaded.childViews().size(), 1u);
    EXPECT_EQ(reloaded.childViews()[0]->name(), "writtenChild");
}

TEST_F(NewuiFileFixture, WriteRootViewFailsWithEmptyBundleName) {
    TestOwner owner;
    auto& root = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    EXPECT_FALSE(newui::Bundle::instance().writeRootView(root, ""));
}

// The real point of writeRootView() over writeView(): a Frame-shaped file
// already on disk (title/bounds, as a real Frame elsewhere would still
// loadFrame() from) keeps its other top-level keys when only the
// rootView is re-saved through a Frame-less DesignerEditor-style edit.
TEST_F(NewuiFileFixture, WriteRootViewPreservesOtherTopLevelKeysFromAnExistingFile) {
    trackFile("BundleWriteRootViewMerge");

    TestOwner owner;
    auto& originalFrame = *owner.make<newui::Frame>();
    originalFrame.setName("BundleWriteRootViewMerge");
    originalFrame.setTitle("Original Frame Title");
    originalFrame.setBounds(newui::Rect(5, 6, 400, 300));
    newui::SubView* oldChild = new newui::SubView();
    oldChild->setName("oldChild");
    originalFrame.rootView().addChild(oldChild);
    ASSERT_TRUE(newui::Bundle::instance().writeFrame(originalFrame));

    // A totally separate, Frame-less RootView - standing in for
    // DesignerEditor's own standalone tree - with different content.
    auto& editedRoot = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    newui::SubView* newChild = new newui::SubView();
    newChild->setName("newChild");
    editedRoot.addChild(newChild);

    ASSERT_TRUE(newui::Bundle::instance().writeRootView(editedRoot, "BundleWriteRootViewMerge"));

    auto& reloadedFrame = *owner.make<newui::Frame>();
    reloadedFrame.setName("BundleWriteRootViewMerge");
    ASSERT_TRUE(newui::Bundle::instance().loadFrame(reloadedFrame));

    // title/bounds survived - never touched by writeRootView().
    EXPECT_EQ(reloadedFrame.getTitle(), "Original Frame Title");
    EXPECT_EQ(reloadedFrame.getBounds(), newui::Rect(5, 6, 400, 300));

    // rootView reflects the new edit, not the old content.
    ASSERT_EQ(reloadedFrame.rootView().childViews().size(), 1u);
    EXPECT_EQ(reloadedFrame.rootView().childViews()[0]->name(), "newChild");
}

namespace {

    // *FromFile()/*ToFile() resolve against an arbitrary absolute path, so
    // this fixture uses a plain temp dir, not resourcesDir().
    class NewuiAbsolutePathFixture : public ::testing::Test {
    protected:
        void SetUp() override {
            char tempPathBuf[MAX_PATH]{};
            ::GetTempPathA(MAX_PATH, tempPathBuf);
            dir_ = std::string(tempPathBuf) + "NewuiAbsolutePathFixture";
            ::CreateDirectoryA(dir_.c_str(), nullptr);
        }

        void TearDown() override {
            for (const std::string& path : writtenPaths_) {
                ::DeleteFileA(path.c_str());
            }
            ::RemoveDirectoryA(dir_.c_str());
        }

        // dir_ + "\" + fileName, tracked for TearDown() cleanup.
        std::string pathFor(const std::string& fileName) {
            std::string path = dir_ + "\\" + fileName;
            writtenPaths_.push_back(path);
            return path;
        }

        void writeFile(const std::string& fileName, const std::string& contents) {
            std::ofstream file(pathFor(fileName), std::ios::binary);
            file << contents;
        }

        std::string dir_;

    private:
        std::vector<std::string> writtenPaths_;
    };

}

TEST_F(NewuiAbsolutePathFixture, LoadFrameFromFileAppliesTitleAndRebuildsRootViewChildren) {
    writeFile("AbsFrame1.newui", R"({
        type: "Frame",
        title: "Loaded Title",
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "child1" },
            ],
        },
    })");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    EXPECT_TRUE(newui::Bundle::instance().loadFrameFromFile(frame, pathFor("AbsFrame1.newui")));

    EXPECT_EQ(frame.getTitle(), "Loaded Title");
    ASSERT_EQ(frame.rootView().childViews().size(), 1u);
    EXPECT_EQ(frame.rootView().childViews()[0]->name(), "child1");
}

TEST_F(NewuiAbsolutePathFixture, LoadFrameFromFileFailsForMissingFile) {
    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    EXPECT_FALSE(newui::Bundle::instance().loadFrameFromFile(frame, pathFor("NoSuchFile.newui")));
}

TEST_F(NewuiAbsolutePathFixture, LoadRootViewFromFileWorksWithAnArbitraryPath) {
    writeFile("AbsFrameless.newui", R"({
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "onlyChild" },
            ],
        },
    })");

    TestOwner owner;
    auto& root = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    EXPECT_TRUE(newui::Bundle::instance().loadRootViewFromFile(root, pathFor("AbsFrameless.newui")));

    ASSERT_EQ(root.childViews().size(), 1u);
    EXPECT_EQ(root.childViews()[0]->name(), "onlyChild");
}

TEST_F(NewuiAbsolutePathFixture, LoadRootViewFromFileFailsWhenPathIsEmpty) {
    TestOwner owner;
    auto& root = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    EXPECT_FALSE(newui::Bundle::instance().loadRootViewFromFile(root, ""));
}

TEST_F(NewuiAbsolutePathFixture, LoadRootViewFromFileIntoARegisteredProxyTypeAlsoWorks) {
    writeFile("AbsProxyLoad.newui", R"({
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "onlyChild" },
            ],
        },
    })");

    TestOwner owner;
    auto& proxy = *owner.make<newui::RootViewProxy>();
    EXPECT_TRUE(newui::Bundle::instance().loadRootViewFromFile(proxy, pathFor("AbsProxyLoad.newui")));

    ASSERT_EQ(proxy.childViews().size(), 1u);
    EXPECT_EQ(proxy.childViews()[0]->name(), "onlyChild");
}

TEST_F(NewuiAbsolutePathFixture, LoadRootViewFromFileWithDesignModePropagatesDesignTimeOntoFreshChildren) {
    writeFile("AbsProxyDesignMode.newui", R"({
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "onlyChild" },
            ],
        },
    })");

    TestOwner owner;
    auto& proxy = *owner.make<newui::RootViewProxy>();
    ASSERT_TRUE(newui::Bundle::instance().loadRootViewFromFile(proxy, pathFor("AbsProxyDesignMode.newui"), /*designMode=*/true));

    ASSERT_EQ(proxy.childViews().size(), 1u);
    EXPECT_TRUE(proxy.childViews()[0]->isDesignTime());
}

TEST_F(NewuiAbsolutePathFixture, WriteRootViewToFileRoundTripsChildrenWithNoExistingFile) {
    std::string path = pathFor("AbsWriteFresh.newui");

    TestOwner owner;
    auto& root = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    newui::SubView* child = new newui::SubView();
    child->setName("writtenChild");
    root.addChild(child);

    ASSERT_TRUE(newui::Bundle::instance().writeRootViewToFile(root, path));

    auto& reloaded = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    ASSERT_TRUE(newui::Bundle::instance().loadRootViewFromFile(reloaded, path));
    ASSERT_EQ(reloaded.childViews().size(), 1u);
    EXPECT_EQ(reloaded.childViews()[0]->name(), "writtenChild");
}

TEST_F(NewuiAbsolutePathFixture, WriteRootViewToFileFailsWithEmptyPath) {
    TestOwner owner;
    auto& root = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    EXPECT_FALSE(newui::Bundle::instance().writeRootViewToFile(root, ""));
}

TEST_F(NewuiAbsolutePathFixture, WriteRootViewToFilePreservesOtherTopLevelKeysFromAnExistingFile) {
    std::string path = pathFor("AbsWriteMerge.newui");
    writeFile("AbsWriteMerge.newui", R"({
        title: "Original Frame Title",
        rootView: {
            type: "RootView",
            childViews: [
                { type: "SubView", name: "oldChild" },
            ],
        },
    })");

    TestOwner owner;
    auto& editedRoot = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    newui::SubView* newChild = new newui::SubView();
    newChild->setName("newChild");
    editedRoot.addChild(newChild);

    ASSERT_TRUE(newui::Bundle::instance().writeRootViewToFile(editedRoot, path));

    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    EXPECT_NE(ss.str().find("Original Frame Title"), std::string::npos);  // survived - never touched by writeRootViewToFile()

    auto& reloadedRoot = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    ASSERT_TRUE(newui::Bundle::instance().loadRootViewFromFile(reloadedRoot, path));
    ASSERT_EQ(reloadedRoot.childViews().size(), 1u);
    EXPECT_EQ(reloadedRoot.childViews()[0]->name(), "newChild");  // reflects the new edit, not the old content
}

TEST_F(NewuiAbsolutePathFixture, WriteRootViewToFileNeverTouchesBundleResourcesDir) {
    std::string path = pathFor("AbsWriteNoResourcesDirTouch.newui");

    TestOwner owner;
    auto& root = *owner.make<newui::RootView>(nullptr, newui::Rect(0, 0, 10, 10), "standaloneRoot");
    ASSERT_TRUE(newui::Bundle::instance().writeRootViewToFile(root, path));

    std::string wouldBeBundlePath = newui::Bundle::instance().resourcesDir() + "\\AbsWriteNoResourcesDirTouch.newui.newui";
    DWORD attrs = ::GetFileAttributesA(wouldBeBundlePath.c_str());
    EXPECT_EQ(attrs, INVALID_FILE_ATTRIBUTES);
}

TEST_F(NewuiFileFixture, WriteDialogDelegatesToUnderlyingFrame) {
    trackFile("BundleWriteFrame2");

    TestOwner owner;
    auto& dialog = *owner.make<newui::Dialog>();
    dialog.setName("BundleWriteFrame2");
    dialog.setTitle("Written Dialog Title");

    ASSERT_TRUE(newui::Bundle::instance().writeDialog(dialog));

    auto& reloaded = *owner.make<newui::Frame>();
    reloaded.setName("BundleWriteFrame2");
    ASSERT_TRUE(newui::Bundle::instance().loadFrame(reloaded));
    EXPECT_EQ(reloaded.getTitle(), "Written Dialog Title");
}

TEST_F(NewuiFileFixture, WriteViewRoundTripsUsingItsRealRuntimeType) {
    trackFile("BundleWritePanel");

    TestOwner owner;
    auto& panel = *owner.make<newui::SubView>();
    panel.setName("writtenPanel");

    newui::SubView* grandchild = new newui::SubView();
    grandchild->setName("writtenGrandchild");
    panel.addChild(grandchild);

    ASSERT_TRUE(newui::Bundle::instance().writeView(panel, "BundleWritePanel"));

    newui::View* reloaded = newui::Bundle::instance().loadView("BundleWritePanel");
    ASSERT_NE(reloaded, nullptr);

    EXPECT_EQ(reloaded->name(), "writtenPanel");
    ASSERT_EQ(reloaded->childViews().size(), 1u);
    EXPECT_EQ(reloaded->childViews()[0]->name(), "writtenGrandchild");

    reloaded->destroy();
    delete reloaded;
}

TEST_F(NewuiFileFixture, WriteViewFailsWithEmptyName) {
    TestOwner owner;
    auto& panel = *owner.make<newui::SubView>();
    EXPECT_FALSE(newui::Bundle::instance().writeView(panel, ""));
}

// Real, previously-not-reflected-at-all properties (HANDOFF.md's entry on
// teaching ClassBuilder::property()/reflectgen to pair a T*-or-T&-
// returning getter against an ownership-taking std::unique_ptr<T> setter -
// View::layout()/setLayout(), View::style()/setStyle()) - round-tripped
// through the same real Bundle::writeView()/loadView() path the plain
// tree-structure tests above already use, not just "the build didn't
// break".
TEST_F(NewuiFileFixture, WriteViewRoundTripsItsLayoutAndStyle) {
    trackFile("BundleWriteLayoutStyle");

    TestOwner owner;
    auto& panel = *owner.make<newui::SubView>();
    panel.setName("layoutStylePanel");
    auto flex = std::make_unique<newui::FlexLayout>(newui::Orientation::Horizontal);
    flex->setSpacing(7.0f);
    flex->setPadding(3.0f);
    panel.setLayout(std::move(flex));

    auto label = std::make_unique<newui::LabelStyle>();
    label->setText("Hello from style()");
    panel.setStyle(std::move(label));

    ASSERT_TRUE(newui::Bundle::instance().writeView(panel, "BundleWriteLayoutStyle"));

    newui::View* reloaded = newui::Bundle::instance().loadView("BundleWriteLayoutStyle");
    ASSERT_NE(reloaded, nullptr);

    auto* reloadedLayout = dynamic_cast<newui::FlexLayout*>(reloaded->layout());
    ASSERT_NE(reloadedLayout, nullptr);
    EXPECT_EQ(reloadedLayout->orientation(), newui::Orientation::Horizontal);
    EXPECT_FLOAT_EQ(reloadedLayout->spacing(), 7.0f);
    EXPECT_FLOAT_EQ(reloadedLayout->padding(), 3.0f);

    auto* reloadedStyle = dynamic_cast<newui::LabelStyle*>(&reloaded->style());
    ASSERT_NE(reloadedStyle, nullptr);
    EXPECT_EQ(reloadedStyle->text(), "Hello from style()");

    reloaded->destroy();
    delete reloaded;
}

// A GridLayout's row/column tracks were written to the file but never read back (rows()/columns()
// had no setters, so the reader had nothing to assign through) - a saved grid reloaded with no
// tracks at all and every child lost its cell.
TEST_F(NewuiFileFixture, WriteViewRoundTripsAGridLayoutsTracksAndSpacing) {
    trackFile("BundleWriteGridTracks");

    TestOwner owner;
    auto& panel = *owner.make<newui::SubView>();
    auto grid = std::make_unique<newui::GridLayout>();
    grid->addFixedRow(40.0f);
    grid->addStarRow(2.0f);
    grid->addAutoRow();
    grid->addAutoColumn();
    grid->addStarColumn(1.0f);
    grid->setRowSpacing(3.0f);
    grid->setColumnSpacing(5.0f);
    panel.setLayout(std::move(grid));

    ASSERT_TRUE(newui::Bundle::instance().writeView(panel, "BundleWriteGridTracks"));
    newui::View* reloaded = newui::Bundle::instance().loadView("BundleWriteGridTracks");
    ASSERT_NE(reloaded, nullptr);

    auto* layout = dynamic_cast<newui::GridLayout*>(reloaded->layout());
    ASSERT_NE(layout, nullptr);
    ASSERT_EQ(layout->rows().size(), 3u);
    EXPECT_EQ(layout->rows()[0].kind, newui::GridTrackKind::Fixed);
    EXPECT_FLOAT_EQ(layout->rows()[0].value, 40.0f);
    EXPECT_EQ(layout->rows()[1].kind, newui::GridTrackKind::Star);
    EXPECT_FLOAT_EQ(layout->rows()[1].value, 2.0f);
    EXPECT_EQ(layout->rows()[2].kind, newui::GridTrackKind::Auto);
    ASSERT_EQ(layout->columns().size(), 2u);
    EXPECT_EQ(layout->columns()[0].kind, newui::GridTrackKind::Auto);
    EXPECT_EQ(layout->columns()[1].kind, newui::GridTrackKind::Star);
    EXPECT_FLOAT_EQ(layout->rowSpacing(), 3.0f);
    EXPECT_FLOAT_EQ(layout->columnSpacing(), 5.0f);

    reloaded->destroy();
    delete reloaded;
}

// ---------------------------------------------------------------------
// Animation persistence - see HANDOFF.md's own entry on this pass. Round-
// trips a real Animation targeting a real View-tree property (Slider::
// value(), reflectgen-registered - see controls.h) through Bundle::
// writeFrame()/loadFrame(), same as this file's other WriteFrame*/
// LoadFrame* tests do for ordinary View properties.
TEST_F(NewuiFileFixture, WriteFrameThenLoadFrameRoundTripsAnAnimationTargetingARealViewProperty) {
    trackFile("BundleAnimationFrame1");

    newui::AnimationTargetRegistry::registerTarget<newui::Slider, float>();

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleAnimationFrame1");

    newui::Slider* slider = new newui::Slider();
    slider->setName("mySlider");
    slider->setValue(0.0f);
    frame.rootView().addChild(slider);

    auto* valueProp = newui::PropertyManager::registerProperty<float>(slider, "value");
    newui::Animation* anim = newui::AnimationManager::addAnimation("sliderAnim", 0, 10);
    newui::Key* startKey = anim->addKey("start", 0);
    startKey->setValue(valueProp, 0.0f);
    newui::Key* endKey = anim->addKey("end", 10);
    endKey->setValue(valueProp, 100.0f);

    ASSERT_TRUE(newui::Bundle::instance().writeFrame(frame));

    newui::AnimationManager::clear();
    newui::PropertyManager::clear();

    auto& reloaded = *owner.make<newui::Frame>();
    reloaded.setName("BundleAnimationFrame1");
    ASSERT_TRUE(newui::Bundle::instance().loadFrame(reloaded));

    ASSERT_EQ(reloaded.rootView().childViews().size(), 1u);
    newui::Slider* reloadedSlider = static_cast<newui::Slider*>(reloaded.rootView().childViews()[0]);
    EXPECT_EQ(reloadedSlider->name(), "mySlider");

    // Real, reproduced bug (HANDOFF.md's entry on making View::layout()/
    // style() genuinely reflected properties, which is what first
    // exposed this): Slider's own constructor already builds and
    // addChild()'s a real thumb_ before any reflection reading starts -
    // childViews' add-only reconstruction used to have no way to know
    // that, and added a second (then third, ...) duplicate thumb on
    // every loadFrame() call. Exactly one child expected here, and it
    // should be the SAME object Slider::thumb() itself already points
    // at (identity preserved, not a fresh unrelated reconstruction) -
    // this specific slider round-trips its own style() too (a real
    // ThemedTrackbarThumbStyle on the thumb), which is what originally
    // crashed: reconstructing thumb's style via a fresh new/delete cycle
    // left Slider's own non-owning thumbStyle_ pointer dangling.
    ASSERT_EQ(reloadedSlider->childViews().size(), 1u);
    EXPECT_EQ(reloadedSlider->childViews()[0], reloadedSlider->thumb());

    ASSERT_EQ(newui::AnimationManager::animations().size(), 1u);
    newui::Animation* reloadedAnim = newui::AnimationManager::animations()[0].get();
    EXPECT_EQ(reloadedAnim->name(), "sliderAnim");
    EXPECT_EQ(reloadedAnim->startTime(), 0u);
    EXPECT_EQ(reloadedAnim->duration(), 10u);
    ASSERT_EQ(reloadedAnim->keys().size(), 2u);

    reloadedAnim->processFrame(10);
    EXPECT_FLOAT_EQ(reloadedSlider->value(), 100.0f);

    reloadedAnim->processFrame(0);
    EXPECT_FLOAT_EQ(reloadedSlider->value(), 0.0f);

    newui::AnimationManager::clear();
    newui::PropertyManager::clear();
}

// Real, reproduced crash: a ScrollView's own constructor builds its viewport and bars before any reading starts, so reading a saved
// "childViews" matches each saved child to the existing one at the same position. A saved ListView in the first slot does not match the
// viewport (a plain SubView), and the reader used to remove the viewport through ScrollView::removeChild(), free it, and then add the
// ListView to a ScrollView whose viewport_ was null. The ScrollView keeps its chrome now and the saved child goes into the viewport.
TEST_F(NewuiFileFixture, LoadViewPutsAListViewSavedInsideAScrollViewIntoItsViewport) {
    writeFile("BundleScrollViewListPanel", R"({
        type: "SubView",
        name: "panel",
        childViews: [
            {
                type: "ScrollView",
                name: "scroll",
                childViews: [
                    { type: "ListView", name: "list" },
                ],
            },
        ],
    })");

    newui::View* loaded = newui::Bundle::instance().loadView("BundleScrollViewListPanel");
    ASSERT_NE(loaded, nullptr);
    auto* scroll = dynamic_cast<newui::ScrollView*>(loaded->findView("scroll"));
    ASSERT_NE(scroll, nullptr);
    auto* list = dynamic_cast<newui::ListView*>(loaded->findView("list"));
    ASSERT_NE(list, nullptr);

    // The viewport and both bars are still there, and the list is inside the viewport rather than beside it.
    EXPECT_EQ(scroll->childViews().size(), 3u);
    ASSERT_NE(list->parent(), nullptr);
    EXPECT_EQ(list->parent()->parent(), scroll);
    (void)scroll->contentOrigin();   // used viewport_ unconditionally

    loaded->destroy();
    delete loaded;
}

TEST(Bundle, AppNameFallsBackToApplicationNameWithoutInfoJson) {
    newui::Application::instance().setName("bundle-test-app");
    EXPECT_EQ(newui::Bundle::instance().appName(), "bundle-test-app");

    // The fallback isn't frozen on the first name it happened to see -
    // confirms appName_ (the Info.json-only cache) was never overwritten
    // by it.
    newui::Application::instance().setName("bundle-test-app-renamed");
    EXPECT_EQ(newui::Bundle::instance().appName(), "bundle-test-app-renamed");
}

// A TabControl saves its structure (strip + pages) and loads back through childViews, but its
// tab buttons are rebuilt rather than serialized - each TabPage carries its own title, and the
// pages area re-creates a button for every page attached to it.
TEST_F(NewuiFileFixture, WriteFrameThenLoadFrameRoundTripsATabControlsTabsAndTitles) {
    trackFile("BundleTabControlFrame1");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleTabControlFrame1");

    auto* tabs = new newui::TabControl();
    tabs->setName("myTabs");
    auto* first = new newui::TabPage();
    first->setName("firstPage");
    tabs->addTab("Alpha", first);
    auto* second = new newui::TabPage();
    second->setName("secondPage");
    tabs->addTab("Beta", second);
    frame.rootView().addChild(tabs);

    ASSERT_TRUE(newui::Bundle::instance().writeFrame(frame));

    auto& reloaded = *owner.make<newui::Frame>();
    reloaded.setName("BundleTabControlFrame1");
    ASSERT_TRUE(newui::Bundle::instance().loadFrame(reloaded));

    ASSERT_EQ(reloaded.rootView().childViews().size(), 1u);
    auto* loaded = dynamic_cast<newui::TabControl*>(reloaded.rootView().childViews()[0]);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->name(), "myTabs");

    // Exactly the constructor-built strip and pages area - nothing duplicated.
    EXPECT_EQ(loaded->childViews().size(), 2u);
    ASSERT_EQ(loaded->tabCount(), 2u);
    EXPECT_EQ(loaded->tabButton(0)->name(), "Alpha");
    EXPECT_EQ(loaded->tabButton(1)->name(), "Beta");
    EXPECT_EQ(loaded->page(0)->name(), "firstPage");
    EXPECT_EQ(loaded->page(1)->name(), "secondPage");
    EXPECT_EQ(loaded->selectedIndex(), 0u);
    EXPECT_TRUE(loaded->tabButton(0)->isInternal());

    // The reloaded tabs still work.
    loaded->tabButton(1)->onMouseDown(*loaded->tabButton(1), newui::Point(1, 1), 0, 0);
    EXPECT_EQ(loaded->selectedIndex(), 1u);
}

// A ListView's model is a reflected property whose setter takes ownership (the controller owns
// it), so a StringListModel and its rows save with the design and are rebuilt - and attached -
// when it loads.
TEST_F(NewuiFileFixture, WriteFrameThenLoadFrameRoundTripsAListViewsStringListModel) {
    trackFile("BundleListModelFrame1");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleListModelFrame1");

    auto* list = new newui::ListView();
    list->setName("myList");
    auto* model = new newui::StringListModel();
    model->items() = { "alpha", "beta", "gamma" };
    list->setModel(model);
    frame.rootView().addChild(list);

    ASSERT_TRUE(newui::Bundle::instance().writeFrame(frame));

    auto& reloaded = *owner.make<newui::Frame>();
    reloaded.setName("BundleListModelFrame1");
    ASSERT_TRUE(newui::Bundle::instance().loadFrame(reloaded));

    ASSERT_EQ(reloaded.rootView().childViews().size(), 1u);
    auto* loaded = dynamic_cast<newui::ListView*>(reloaded.rootView().childViews()[0]);
    ASSERT_NE(loaded, nullptr);

    auto* loadedModel = dynamic_cast<newui::StringListModel*>(loaded->model());
    ASSERT_NE(loadedModel, nullptr) << "no StringListModel was restored";
    ASSERT_EQ(loadedModel->items().size(), 3u);
    EXPECT_EQ(loadedModel->items()[0], "alpha");
    EXPECT_EQ(loadedModel->items()[2], "gamma");

    // Attached to the view's controller, not just held, and owned by it.
    EXPECT_EQ(loaded->controller().itemCount(), 3u);
    EXPECT_EQ(loadedModel->owner(), &loaded->controller());
}

// Same as the ListView test above, for TreeView + StringTreeModel - rows() is a reflected
// collection of TreeRow (itself a plain reflected struct, like GridLayout's own GridTrack), so
// nesting survives the round trip too, not just the flat text.
TEST_F(NewuiFileFixture, WriteFrameThenLoadFrameRoundTripsATreeViewsStringTreeModel) {
    trackFile("BundleTreeModelFrame1");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleTreeModelFrame1");

    auto* tree = new newui::TreeView();
    tree->setName("myTree");
    auto* model = new newui::StringTreeModel();
    model->rows() = { { 0, "Fruits" }, { 1, "Apple" }, { 0, "Vegetables" } };
    tree->setModel(model);
    frame.rootView().addChild(tree);

    ASSERT_TRUE(newui::Bundle::instance().writeFrame(frame));

    auto& reloaded = *owner.make<newui::Frame>();
    reloaded.setName("BundleTreeModelFrame1");
    ASSERT_TRUE(newui::Bundle::instance().loadFrame(reloaded));

    ASSERT_EQ(reloaded.rootView().childViews().size(), 1u);
    auto* loaded = dynamic_cast<newui::TreeView*>(reloaded.rootView().childViews()[0]);
    ASSERT_NE(loaded, nullptr);

    auto* loadedModel = dynamic_cast<newui::StringTreeModel*>(loaded->model());
    ASSERT_NE(loadedModel, nullptr) << "no StringTreeModel was restored";
    ASSERT_EQ(loadedModel->rows().size(), 3u);
    EXPECT_EQ(loadedModel->rows()[1].depth, 1u);
    EXPECT_EQ(loadedModel->rows()[1].text, "Apple");

    // Attached to the view's controller, not just held - and the nesting is real, not just
    // three flat rows.
    EXPECT_EQ(loadedModel->childCount({0}), 1u);
    EXPECT_EQ(loaded->controller().visibleCount(), 2u);   // "Fruits" (collapsed) + "Vegetables"
}

// MenuItem's children and MenuBar's menus are reflected collections, so a whole menu tree -
// nested submenus included - survives a save/load, and the loaded bar rebuilds its buttons.
TEST_F(NewuiFileFixture, WriteFrameThenLoadFrameRoundTripsAMenuBarsMenuTree) {
    trackFile("BundleMenuBarFrame1");

    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleMenuBarFrame1");

    auto* bar = new newui::MenuBar();
    bar->setName("myMenuBar");
    auto* file = new newui::MenuItem("File");
    file->addChild(new newui::MenuItem("Open"));
    auto* recent = new newui::MenuItem("Recent");
    recent->addChild(new newui::MenuItem("a.txt"));
    file->addChild(recent);
    file->addChild(newui::MenuItem::Separator());
    auto* exitItem = new newui::MenuItem("Exit");
    exitItem->setShortcutText("Alt+F4");
    file->addChild(exitItem);
    bar->addMenu(file);
    bar->addMenu(new newui::MenuItem("Edit"));
    frame.rootView().addChild(bar);

    ASSERT_TRUE(newui::Bundle::instance().writeFrame(frame));

    auto& reloaded = *owner.make<newui::Frame>();
    reloaded.setName("BundleMenuBarFrame1");
    ASSERT_TRUE(newui::Bundle::instance().loadFrame(reloaded));

    ASSERT_EQ(reloaded.rootView().childViews().size(), 1u);
    auto* loaded = dynamic_cast<newui::MenuBar*>(reloaded.rootView().childViews()[0]);
    ASSERT_NE(loaded, nullptr);

    ASSERT_EQ(loaded->menus().size(), 2u);
    newui::MenuItem* loadedFile = loaded->menus()[0];
    EXPECT_EQ(loadedFile->text(), "File");
    EXPECT_EQ(loadedFile->parent(), &loaded->root());
    EXPECT_EQ(loaded->menus()[1]->text(), "Edit");

    ASSERT_EQ(loadedFile->children().size(), 4u);
    EXPECT_EQ(loadedFile->children()[0]->text(), "Open");
    newui::MenuItem* loadedRecent = loadedFile->children()[1];
    ASSERT_EQ(loadedRecent->children().size(), 1u);
    EXPECT_EQ(loadedRecent->children()[0]->text(), "a.txt");
    EXPECT_EQ(loadedRecent->children()[0]->parent(), loadedRecent);
    EXPECT_EQ(loadedRecent->children()[0]->owner(), loadedRecent);
    EXPECT_EQ(loadedFile->owner(), &loaded->root());
    EXPECT_TRUE(loadedFile->children()[2]->isSeparator());
    EXPECT_EQ(loadedFile->children()[3]->shortcutText(), "Alt+F4");

    // One button per top-level menu.
    EXPECT_EQ(loaded->childViews().size(), 2u);
}

// The text counterparts the designer's Source view uses - same format as the file versions.
TEST(BundleText, WriteThenLoadRootViewTextRoundTripsAndKeepsOtherTopLevelKeys) {
    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("BundleTextFrame");
    auto* button = new newui::Button();
    button->setName("okButton");
    button->setText("OK");
    frame.rootView().addChild(button);

    const std::string existing = "{ title: \"My Window\", rootView: {} }";
    const std::string text = newui::Bundle::instance().writeRootViewToText(frame.rootView(), existing);
    EXPECT_NE(text.find("My Window"), std::string::npos) << "other top-level keys are kept";
    EXPECT_NE(text.find("okButton"), std::string::npos);

    auto& reloaded = *owner.make<newui::Frame>();
    reloaded.setName("BundleTextFrame");
    std::string error;
    ASSERT_TRUE(newui::Bundle::instance().loadRootViewFromText(reloaded.rootView(), text, false, &error)) << error;
    ASSERT_EQ(reloaded.rootView().childViews().size(), 1u);
    auto* loaded = dynamic_cast<newui::Button*>(reloaded.rootView().childViews()[0]);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->text(), "OK");
}

TEST(BundleText, LoadRootViewFromTextReportsWhereTheTextIsBroken) {
    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    std::string error;
    EXPECT_FALSE(newui::Bundle::instance().loadRootViewFromText(frame.rootView(), "{ rootView: { ", false, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_TRUE(frame.rootView().childViews().empty());
}

TEST(BundleText, LoadRootViewFromTextNeedsARootViewObject) {
    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    std::string error;
    EXPECT_FALSE(newui::Bundle::instance().loadRootViewFromText(frame.rootView(), "{ title: \"x\" }", false, &error));
    EXPECT_NE(error.find("rootView"), std::string::npos);
}

// A design-time load keeps an event's recorded target (the "delegates" block) as a descriptor-only
// listener, so the designer can show it and a save writes it back. The target object (e.g. a
// controller) doesn't exist in the designer's process, so nothing is actually connected.
namespace {
    const newui::reflection::Delegate* findDelegate(const char* className, const char* delegateName,
                                                    std::vector<const newui::reflection::Delegate*>& storage) {
        const newui::reflection::Class* clazz = newui::reflection::classinfo(std::string(className));
        if (clazz == nullptr) {
            return nullptr;
        }
        clazz->allDelegates(storage);
        for (const newui::reflection::Delegate* d : storage) {
            if (d->name() == delegateName) {
                return d;
            }
        }
        return nullptr;
    }

    std::vector<std::string> onClickListeners(newui::Button& button) {
        std::vector<const newui::reflection::Delegate*> storage;
        const newui::reflection::Delegate* d = findDelegate("Button", "onClick", storage);
        return d != nullptr ? d->describedListeners(&button) : std::vector<std::string>{};
    }

    const char* kDescriptor = "this@SaveDialogController.onOkClick";
}

TEST(DelegateDescriptorRoundTrip, AddDescriptorListenerRecordsItOnceAndConnectsNothing) {
    TestOwner owner;
    auto& button = *owner.make<newui::Button>();
    std::vector<const newui::reflection::Delegate*> storage;
    const newui::reflection::Delegate* onClick = findDelegate("Button", "onClick", storage);
    ASSERT_NE(onClick, nullptr);

    EXPECT_TRUE(onClick->addDescriptorListener(&button, kDescriptor));
    EXPECT_TRUE(onClick->addDescriptorListener(&button, kDescriptor));  // already there: no duplicate
    EXPECT_EQ(onClickListeners(button), std::vector<std::string>{kDescriptor});

    EXPECT_FALSE(onClick->addDescriptorListener(&button, ""));
    EXPECT_FALSE(onClick->addDescriptorListener(nullptr, kDescriptor));
}

TEST(DelegateDescriptorRoundTrip, RemoveDescriptorListenerDropsOnlyThatOne) {
    TestOwner owner;
    auto& button = *owner.make<newui::Button>();
    std::vector<const newui::reflection::Delegate*> storage;
    const newui::reflection::Delegate* onClick = findDelegate("Button", "onClick", storage);
    ASSERT_NE(onClick, nullptr);
    const std::string other = "this@SaveDialogController.onCancelClick";
    ASSERT_TRUE(onClick->addDescriptorListener(&button, kDescriptor));
    ASSERT_TRUE(onClick->addDescriptorListener(&button, other));

    EXPECT_TRUE(onClick->removeDescriptorListener(&button, kDescriptor));
    EXPECT_EQ(onClickListeners(button), std::vector<std::string>{other});

    EXPECT_TRUE(onClick->removeDescriptorListener(&button, kDescriptor));   // already gone: nothing to do
    EXPECT_FALSE(onClick->removeDescriptorListener(&button, ""));
    EXPECT_EQ(onClickListeners(button), std::vector<std::string>{other});
}

TEST(DelegateDescriptorRoundTrip, ADesignLoadKeepsTheRecordedTargetAndASaveWritesItBack) {
    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("RoundTripFrame");
    auto* button = new newui::Button();
    button->setName("okButton");
    frame.rootView().addChild(button);
    std::vector<const newui::reflection::Delegate*> storage;
    ASSERT_TRUE(findDelegate("Button", "onClick", storage)->addDescriptorListener(button, kDescriptor));

    const std::string text = newui::Bundle::instance().writeRootViewToText(frame.rootView(), "{}");
    ASSERT_NE(text.find(kDescriptor), std::string::npos) << text;

    // Design-mode load: the descriptor comes back as a listener...
    auto& reloaded = *owner.make<newui::Frame>();
    reloaded.setName("RoundTripFrame");
    std::string error;
    ASSERT_TRUE(newui::Bundle::instance().loadRootViewFromText(reloaded.rootView(), text, true, &error)) << error;
    auto* loaded = dynamic_cast<newui::Button*>(reloaded.rootView().childViews().at(0));
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(onClickListeners(*loaded), std::vector<std::string>{kDescriptor});

    // ...so saving again keeps it (this is what used to be lost on every designer save).
    const std::string saved = newui::Bundle::instance().writeRootViewToText(reloaded.rootView(), "{}");
    EXPECT_NE(saved.find(kDescriptor), std::string::npos) << saved;
}

TEST(DelegateDescriptorRoundTrip, ARuntimeLoadDoesNotAttachRecordedTargets) {
    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    frame.setName("RoundTripFrame");
    auto* button = new newui::Button();
    button->setName("okButton");
    frame.rootView().addChild(button);
    std::vector<const newui::reflection::Delegate*> storage;
    ASSERT_TRUE(findDelegate("Button", "onClick", storage)->addDescriptorListener(button, kDescriptor));
    const std::string text = newui::Bundle::instance().writeRootViewToText(frame.rootView(), "{}");

    auto& reloaded = *owner.make<newui::Frame>();
    reloaded.setName("RoundTripFrame");
    std::string error;
    ASSERT_TRUE(newui::Bundle::instance().loadRootViewFromText(reloaded.rootView(), text, false, &error)) << error;
    auto* loaded = dynamic_cast<newui::Button*>(reloaded.rootView().childViews().at(0));
    ASSERT_NE(loaded, nullptr);
    EXPECT_TRUE(onClickListeners(*loaded).empty()) << "only the designer keeps them";
}

TEST(DelegateDescriptorRoundTrip, AnEntryForAnUnknownDelegateIsIgnored) {
    const std::string text =
        R"({ rootView: { type: "RootView", childViews: [ { type: "Button", name: "b", delegates: { onNoSuchEvent: ["x@Y.z"] } } ] } })";
    TestOwner owner;
    auto& frame = *owner.make<newui::Frame>();
    std::string error;
    ASSERT_TRUE(newui::Bundle::instance().loadRootViewFromText(frame.rootView(), text, true, &error)) << error;
    auto* loaded = dynamic_cast<newui::Button*>(frame.rootView().childViews().at(0));
    ASSERT_NE(loaded, nullptr);
    EXPECT_TRUE(onClickListeners(*loaded).empty());
}
