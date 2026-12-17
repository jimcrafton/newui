# docgen build integration
# ========================
# `newui_docs` regenerates the API reference in docs/reference from the headers in include/newui
# (see tools/docgen/README.md). It is not part of the default build: run it when headers or their
# comments change, and commit the result, so the reference reads on GitHub without building anything.
#
#     cmake --build build --target newui_docs
#
# Uses reflectgen's venv (cmake/ReflectGen.cmake creates it): docgen needs the same `clang` package
# and parses with the same include directories.

set(NEWUI_DOCGEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tools/docgen)
set(NEWUI_DOCGEN_OUTPUT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/docs/reference)

set(docgen_clang_args)
foreach(dir ${NEWUI_REFLECTGEN_BASE_INCLUDE_DIRS} ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/wil/include)
    list(APPEND docgen_clang_args -I${dir})
endforeach()

add_custom_target(newui_docs
    COMMAND ${NEWUI_REFLECTGEN_PYTHON}
        ${NEWUI_DOCGEN_DIR}/docgen.py
        ${CMAKE_CURRENT_SOURCE_DIR}/include/newui
        -o ${NEWUI_DOCGEN_OUTPUT_DIR}
        --json ${CMAKE_CURRENT_BINARY_DIR}/generated/newui_docs.json
        --
        ${docgen_clang_args}
    WORKING_DIRECTORY ${NEWUI_DOCGEN_DIR}
    COMMENT "docgen: regenerating ${NEWUI_DOCGEN_OUTPUT_DIR}"
    VERBATIM
)
