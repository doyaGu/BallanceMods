# MinHook
add_subdirectory(minhook EXCLUDE_FROM_ALL)

# miniz
add_subdirectory(miniz EXCLUDE_FROM_ALL)

# TASSupport
set(TASSUPPORT_SOURCES
        TASSupport.cpp TASSupport.h
        TasReplay.cpp TasReplay.h
        VirtualOrder.cpp VirtualOrder.h
        TASRecord.cpp TASRecord.h
        TASHook.cpp TASHook.h
        physics_RT.cpp physics_RT.h
)

if (COMMAND bml_add_mod)
    bml_add_mod(TASSupport ${TASSUPPORT_SOURCES})
else ()
    add_bml_mod(TASSupport ${TASSUPPORT_SOURCES})
endif ()
target_link_libraries(TASSupport PRIVATE minhook miniz)
install_bml_mod(TASSupport)

option(TASSUPPORT_BUILD_TESTS "Build standalone TAS file tests" OFF)
if (TASSUPPORT_BUILD_TESTS)
    enable_testing()
    add_executable(TASRecordTests tests/TASRecordTests.cpp TASRecord.cpp)
    target_include_directories(TASRecordTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(TASRecordTests PRIVATE miniz VirtoolsSDK::CK2 VirtoolsSDK::VxMath)
    add_test(NAME TASSupport.RecordFormats COMMAND TASRecordTests)
endif ()
