add_library(
    codec
    STATIC
    include/codec/state.h
    include/codec/types.h
    src/atrac9.cpp
    src/decoder.cpp
    src/aac.cpp
    src/h264.cpp
    src/mjpeg.cpp
    src/mp3.cpp
    src/pcm.cpp
    src/player.cpp
)

target_include_directories(codec PUBLIC include)
target_link_libraries(codec PRIVATE ffmpeg libatrac9 util) 

option(VITA3K_AAC_SBR_TESTS "Build AAC SBR output-contract regressions" OFF)
if(VITA3K_AAC_SBR_TESTS AND NOT ANDROID)
    add_executable(aac-sbr-tests tests/aac_sbr_tests.cpp)
    target_link_libraries(aac-sbr-tests PRIVATE codec googletest util ffmpeg)
    add_test(NAME aac-sbr COMMAND aac-sbr-tests)
endif()
