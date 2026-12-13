cmake_minimum_required(VERSION 3.21)
project(VRDesktopSwapper LANGUAGES CXX)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_library(vrchat STATIC native/vrchat.cpp native/client_log.cpp)
target_compile_features(vrchat PUBLIC cxx_std_20)
target_compile_definitions(vrchat PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(vrchat PUBLIC /W4 /EHsc /utf-8)
target_link_libraries(vrchat PRIVATE winhttp crypt32 advapi32 windowsapp shell32 ole32)

add_executable(VRDesktopSwapper WIN32 native/main.cpp)
target_link_libraries(VRDesktopSwapper PRIVATE vrchat shell32 comdlg32 advapi32 windowsapp)

include(CTest)
if(BUILD_TESTING)
    add_executable(instance_test native/instance_test.cpp)
    target_link_libraries(instance_test PRIVATE vrchat)
    add_test(NAME instance_validation COMMAND instance_test)
endif()
