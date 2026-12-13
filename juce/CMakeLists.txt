cmake_minimum_required(VERSION 3.22)

project(EZDJ VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- JUCE（初回の CMake 実行時に GitHub から取得） ----
include(FetchContent)
FetchContent_Declare(
  JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG        8.0.15
  GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

# ---- Rubber Band（音程とテンポを別々に変える。GPL）----
# 1 ファイルでビルドできる single/RubberBandSingle.cpp を使う
FetchContent_Declare(
  rubberband
  GIT_REPOSITORY https://github.com/breakfastquay/rubberband.git
  GIT_TAG        v4.0.0
  GIT_SHALLOW    TRUE
  SOURCE_SUBDIR  do-not-add-subdirectory
)
FetchContent_MakeAvailable(rubberband)

add_library(rubberband STATIC "${rubberband_SOURCE_DIR}/single/RubberBandSingle.cpp")
target_include_directories(rubberband PUBLIC "${rubberband_SOURCE_DIR}")
target_compile_definitions(rubberband PRIVATE NOMINMAX _USE_MATH_DEFINES)
if(MSVC)
  target_compile_options(rubberband PRIVATE /W0 /bigobj)
endif()

# ASIO を使う場合は Steinberg の ASIO SDK を展開したフォルダを指定する
#   cmake -B build -DEZDJ_ASIO_SDK_DIR="C:/SDKs/asiosdk"
set(EZDJ_ASIO_SDK_DIR "" CACHE PATH "Steinberg ASIO SDK folder (enables ASIO when set)")

juce_add_gui_app(EZDJ
  PRODUCT_NAME "EZDJ"
  COMPANY_NAME "azalea-mosu"
  BUNDLE_ID    "io.github.azalea-mosu.ezdj"
  VERSION      ${PROJECT_VERSION}
)

target_sources(EZDJ PRIVATE
  Source/Main.cpp
  Source/MainComponent.cpp
  Source/AudioEngine.cpp
  Source/DeckComponent.cpp
  Source/MixerComponent.cpp
  Source/MediaFoundationFormat.cpp
  Source/Analysis.cpp
)

if(WIN32)
  # Media Foundation（.m4a などの AAC / ALAC を読む）
  target_link_libraries(EZDJ PRIVATE mfplat mfreadwrite mfuuid ole32)
endif()

target_compile_definitions(EZDJ PRIVATE
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_USE_MP3AUDIOFORMAT=1
  JUCE_USE_WINDOWS_MEDIA_FORMAT=1
  JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:EZDJ,JUCE_PRODUCT_NAME>"
  JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:EZDJ,JUCE_VERSION>"
)

if(EZDJ_ASIO_SDK_DIR)
  if(NOT EXISTS "${EZDJ_ASIO_SDK_DIR}/common/iasiodrv.h")
    message(FATAL_ERROR "ASIO SDK が見つかりません: ${EZDJ_ASIO_SDK_DIR}/common/iasiodrv.h")
  endif()
  target_compile_definitions(EZDJ PRIVATE JUCE_ASIO=1)
  target_include_directories(EZDJ PRIVATE "${EZDJ_ASIO_SDK_DIR}/common")
  message(STATUS "EZDJ: ASIO enabled (${EZDJ_ASIO_SDK_DIR})")
endif()

if(MSVC)
  # ソース中の日本語（UTF-8）を正しく扱う
  target_compile_options(EZDJ PRIVATE /utf-8)
endif()

target_link_libraries(EZDJ
  PRIVATE
    rubberband
    juce::juce_audio_utils
    juce::juce_audio_devices
    juce::juce_audio_formats
    juce::juce_gui_extra
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags
)
