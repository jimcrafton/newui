// Off-Windows stand-in for the global test environment in test_reflection.cpp (which includes controls.h and so can't build off Windows
// yet): runs the generated registerReflectionData() once before any test, so classinfo<T>() is populated.
// Drop this file once test_reflection.cpp builds off Windows.
#include <gtest/gtest.h>

extern void registerReflectionData();

namespace {

class ReflectionDataEnvironment : public ::testing::Environment {
public:
    void SetUp() override { registerReflectionData(); }
};

::testing::Environment* const g_reflectionDataEnv =
    ::testing::AddGlobalTestEnvironment(new ReflectionDataEnvironment());

}  // namespace
