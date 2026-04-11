cmake_minimum_required(VERSION 3.16)
project(PhoneCamProMac LANGUAGES CXX OBJCXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.14")

find_library(CORE_FOUNDATION CoreFoundation REQUIRED)
find_library(CORE_MEDIA_IO CoreMediaIO REQUIRED)
find_library(IO_KIT IOKit REQUIRED)
find_library(CORE_VIDEO CoreVideo REQUIRED)
find_library(FOUNDATION Foundation REQUIRED)

add_library(PhoneCamPro SHARED
    PhoneCamPluginMac.cpp
)

set_target_properties(PhoneCamPro PROPERTIES
    BUNDLE TRUE
    BUNDLE_EXTENSION "plugin"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/Info.plist"
    OUTPUT_NAME "PhoneCamPro"
)

target_link_libraries(PhoneCamPro
    ${CORE_FOUNDATION}
    ${CORE_MEDIA_IO}
    ${IO_KIT}
    ${CORE_VIDEO}
    ${FOUNDATION}
)

install(TARGETS PhoneCamPro
    BUNDLE DESTINATION "/Library/CoreMediaIO/Plug-Ins/DAL"
)
