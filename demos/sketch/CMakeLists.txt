# sketch - vector editor demo (see ../PLAN.md).

add_executable(sketch MACOSX_BUNDLE
    main.cpp
    canvasview.h canvasview.cpp
    canvastools.cpp
    texttool.cpp
    cuttools.cpp
    artboardtool.cpp
    transformtools.cpp
    guides.cpp
    cursorset.h cursorset.cpp
    shapetools.h shapetools.cpp
    pathops.h pathops.cpp
    textoutline.h textoutline.cpp
    gzip.h gzip.cpp
    sketchbin.h sketchbin.cpp
    gradientbar.h gradientbar.cpp
    swatchgrid.h swatchgrid.cpp
    pagepreview.h pagepreview.cpp
    stylepanel.h stylepanel.cpp
    transformpanel.h transformpanel.cpp
    layertree.h layertree.cpp
    layerspanel.h layerspanel.cpp
    artboardpanel.h artboardpanel.cpp
    librarypanel.h librarypanel.cpp
    brushpanel.h brushpanel.cpp
    brush.h brush.cpp
    pathflatten.h pathflatten.cpp
    imagedata.h imagedata.cpp
    textwarp.h textwarp.cpp
    documenttextpath.cpp
    documentimages.cpp
    documentexpand.cpp
    pdfexport.h pdfexport.cpp
    documentbrushes.cpp
    textpanel.h textpanel.cpp
    numberscrubber.h numberscrubber.cpp
    sketchcolor.h sketchcolor.cpp
    sketchobject.h sketchobject.cpp
    sketchdocument.h sketchdocument.cpp
    documentcutting.cpp
    documentpaths.cpp
    documenttransform.cpp
    documentguides.cpp
    documentlayers.cpp
    documentswatches.cpp
    documentselect.cpp
    documentclip.cpp
    documentsymbols.cpp
    documentartboards.cpp
    documenttrace.cpp
    imagetrace.h imagetrace.cpp
    sketchsvg.h sketchsvg.cpp
    sketchexport.h sketchexport.cpp
    sketchcontroller.h sketchcontroller.cpp
    sketchcommands.h sketchcommands.cpp
    sketchwindow.h sketchwindow.cpp
    sketchchecks.h sketchchecks.cpp
    newdocumentmodel.h newdocumentmodel.cpp
    newdocumentdialog.h newdocumentdialog.cpp
    tracedialog.h tracedialog.cpp
)

target_link_libraries(sketch PRIVATE newui zlib_static)
if(WIN32)
    target_link_libraries(sketch PRIVATE windowscodecs ole32)
elseif(APPLE)
    # imagedata.cpp decodes pictures with ImageIO (the counterpart of Windows Imaging Component).
    target_link_libraries(sketch PRIVATE "-framework ImageIO")
    # MACOSX_BUNDLE (ignored elsewhere) makes a real .app bundle.
    set_target_properties(sketch PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME sketch
        MACOSX_BUNDLE_GUI_IDENTIFIER org.newui.demos.sketch
        MACOSX_BUNDLE_BUNDLE_VERSION 1
        MACOSX_BUNDLE_SHORT_VERSION_STRING 1.0
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER org.newui.demos.sketch)
endif()

# GUI automation (see automation.md at the repository root): `sketch.exe --automation <pipe>` lets the Python GUI tests in demos/sketch/tests/gui (driver: tools/guitest) drive the
# window. Never in a release build: Release, MinSizeRel and RelWithDebInfo neither link the server nor define SKETCH_GUI_AUTOMATION,
# whatever the option says (the test is per configuration, so it also holds for Xcode and Visual Studio). Turn the option
# OFF to drop it from Debug builds too.
option(SKETCH_GUI_AUTOMATION "Build sketch with newui's automation server" ON)
if(SKETCH_GUI_AUTOMATION)
    set(_sketch_automation_config "$<NOT:$<CONFIG:Release,MinSizeRel,RelWithDebInfo>>")
    target_link_libraries(sketch PRIVATE "$<${_sketch_automation_config}:newui_automation>")
    target_compile_definitions(sketch PRIVATE "$<${_sketch_automation_config}:SKETCH_GUI_AUTOMATION>")
endif()
target_include_directories(sketch PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# sketch's own reflected classes (CanvasView, GradientBar, SwatchGrid, PagePreview) so sketch.newui can name
# them as "type" - generates registerSketchReflection(), which main() calls after newui's own
# registerReflectionData(). See cmake/ReflectGen.cmake.
newui_add_reflectgen_output(sketch
    SCAN_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
    INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
    REGISTER_FUNCTION registerSketchReflection)

# Resources/ (sketch.newui, icons/*.svg, cursors/*.svg) is copied next to sketch.exe, where
# Bundle looks for it.
newui_add_resources(sketch "${CMAKE_CURRENT_SOURCE_DIR}/Resources")

# Headless tests of the model layer (color, objects, document). Run: sketch_tests.exe
add_executable(sketch_tests
    tests/test_sketch_model.cpp
    sketchcolor.cpp
    sketchobject.cpp
    sketchdocument.cpp
    documentcutting.cpp
    documentpaths.cpp
    documenttransform.cpp
    documentguides.cpp
    documentlayers.cpp
    documentswatches.cpp
    documentselect.cpp
    documentclip.cpp
    documentsymbols.cpp
    documentbrushes.cpp
    brush.cpp
    pathflatten.cpp
    textwarp.cpp
    imagedata.cpp
    documenttextpath.cpp
    documentimages.cpp
    documentexpand.cpp
    pdfexport.cpp
    documentartboards.cpp
    documenttrace.cpp
    imagetrace.cpp
    sketchsvg.cpp
    sketchexport.cpp
    shapetools.cpp
    pathops.cpp
    textoutline.cpp
    gzip.cpp
    numberscrubber.cpp
    sketchbin.cpp
    cursorset.cpp
    newdocumentmodel.cpp
)
target_link_libraries(sketch_tests PRIVATE newui zlib_static GTest::gtest_main)
if(WIN32)
    target_link_libraries(sketch_tests PRIVATE windowscodecs ole32)
elseif(APPLE)
    target_link_libraries(sketch_tests PRIVATE "-framework ImageIO")
endif()
target_include_directories(sketch_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

