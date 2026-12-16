cmake_minimum_required(VERSION 3.21)

project(PDFERA VERSION 0.5.4 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(MUPDF_DIR "${CMAKE_SOURCE_DIR}/third_party/mupdf" CACHE PATH "MuPDF source tree (built)")
option(ERA_TESTS "Build the command-line test tool" ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg Concurrent PrintSupport Network)

file(GLOB ERA_CORE_SOURCES CONFIGURE_DEPENDS src/core/*.cpp src/core/*.h)
file(GLOB ERA_UI_SOURCES CONFIGURE_DEPENDS src/ui/*.cpp src/ui/*.h)
file(GLOB ERA_PLATFORM_SOURCES CONFIGURE_DEPENDS src/platform/*.cpp src/platform/*.h)

# ---------------------------------------------------------------- MuPDF
set(MUPDF_INCLUDES
    "${MUPDF_DIR}/include"
    "${MUPDF_DIR}/thirdparty/tesseract/include"
    "${MUPDF_DIR}/thirdparty/leptonica/src"
    "${MUPDF_DIR}/scripts/tesseract"
    "${MUPDF_DIR}/scripts/leptonica"
    "${MUPDF_DIR}/source/fitz")

if(MSVC)
    set(MUPDF_LIBDIR "${MUPDF_DIR}/platform/win32/x64/Release" CACHE PATH "Folder with the MuPDF static .lib files")
    file(GLOB MUPDF_LIBS "${MUPDF_LIBDIR}/*.lib")
    list(FILTER MUPDF_LIBS EXCLUDE REGEX "(mutool|muraster|mupdf-gl|javaviewer|mu-office|libmupdf-dll|bin2coff|libcurl|freeglut|mupdfcpp)")
    if(NOT MUPDF_LIBS)
        message(FATAL_ERROR "No MuPDF libraries found in ${MUPDF_LIBDIR}")
    endif()
    message(STATUS "MuPDF libraries: ${MUPDF_LIBS}")
else()
    set(MUPDF_LIBDIR "${MUPDF_DIR}/build/release-tesseract" CACHE PATH "Folder with the MuPDF static libraries")
    set(MUPDF_LIBS "${MUPDF_LIBDIR}/libmupdf.a" "${MUPDF_LIBDIR}/libmupdf-third.a")
endif()

add_library(era_core STATIC ${ERA_CORE_SOURCES})
target_include_directories(era_core PUBLIC ${MUPDF_INCLUDES} src)
target_link_libraries(era_core PUBLIC Qt6::Core Qt6::Gui ${MUPDF_LIBS})
if(NOT MSVC)
    target_link_libraries(era_core PUBLIC pthread m dl)
endif()

# ---------------------------------------------------------------- application
set(ERA_RESOURCES resources/resources.qrc)
if(WIN32)
    list(APPEND ERA_RESOURCES resources/app.rc)
endif()

add_executable(pdf-era WIN32 src/main.cpp ${ERA_UI_SOURCES} ${ERA_PLATFORM_SOURCES} ${ERA_RESOURCES})
set_target_properties(pdf-era PROPERTIES OUTPUT_NAME "PDF-ERA")
target_link_libraries(pdf-era PRIVATE era_core Qt6::Widgets Qt6::Svg Qt6::Concurrent Qt6::PrintSupport Qt6::Network)
target_compile_definitions(pdf-era PRIVATE ERA_VERSION="${PROJECT_VERSION}")
target_compile_definitions(era_core PUBLIC ERA_VERSION="${PROJECT_VERSION}")

if(MSVC)
    # Hardening: CFG, ASLR, DEP, CET shadow stack compatibility; full PDB kept out of the package.
    foreach(t era_core pdf-era)
        target_compile_options(${t} PRIVATE /W3 /guard:cf /GS /sdl- /permissive- /Zc:__cplusplus /utf-8 /MP)
    endforeach()
    target_link_options(pdf-era PRIVATE /guard:cf /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /CETCOMPAT
        /DEBUG:FULL /OPT:REF /OPT:ICF /PDBALTPATH:%_PDB%)
    target_link_libraries(pdf-era PRIVATE dbghelp dwmapi advapi32 user32)
    target_link_libraries(era_core PUBLIC advapi32 user32 gdi32 shell32 comdlg32 crypt32 ws2_32 dbghelp)
    target_compile_definitions(pdf-era PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_definitions(era_core PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    # Stay compatible with an older msvcp140.dll that may be found before ours (VS 2022 17.10 mutex change).
    target_compile_definitions(era_core PUBLIC _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR)
else()
    target_compile_options(era_core PRIVATE -Wall -Wno-unused-parameter)
endif()

if(ERA_TESTS)
    add_executable(era-cli tests/era_cli.cpp)
    target_link_libraries(era-cli PRIVATE era_core Qt6::Gui)
    if(MSVC)
        target_compile_options(era-cli PRIVATE /utf-8 /guard:cf /GS)
        target_link_options(era-cli PRIVATE /guard:cf /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /CETCOMPAT)
    endif()
endif()

install(TARGETS pdf-era RUNTIME DESTINATION .)

# GUI self-test of the comment tools (offscreen; not shipped).
find_package(Qt6 COMPONENTS Test QUIET)
if(Qt6Test_FOUND)
    add_executable(era-guitest tests/gui_selftest.cpp ${ERA_UI_SOURCES} ${ERA_PLATFORM_SOURCES} ${ERA_RESOURCES})
    target_link_libraries(era-guitest PRIVATE $<$<PLATFORM_ID:Windows>:dbghelp dwmapi>)
    target_include_directories(era-guitest PRIVATE src)
    target_link_libraries(era-guitest PRIVATE era_core Qt6::Widgets Qt6::Svg Qt6::Concurrent Qt6::PrintSupport Qt6::Network Qt6::Test)
endif()
