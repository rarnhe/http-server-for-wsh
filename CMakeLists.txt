cmake_minimum_required(VERSION 3.20)

project(WshHttpServer
    VERSION 1.0.0
    DESCRIPTION "Minimal C++ COM DLL + HTTP.sys server prototype for WSH JScript"
    LANGUAGES CXX
)

if(NOT WIN32)
    message(FATAL_ERROR "WshHttpServer targets Windows (COM DLL + HTTP.sys).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(WSH_MANIFEST_ARCH "amd64")
else()
    set(WSH_MANIFEST_ARCH "x86")
endif()

configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WshHttpServer.manifest.in
    ${CMAKE_CURRENT_BINARY_DIR}/WshHttpServer.manifest
    @ONLY
)

add_library(WshHttpServer SHARED
    src/ComGuids.h
    src/DllMain.cpp
    src/HttpRequestObject.h
    src/HttpRequestObject.cpp
    src/HttpSysServer.h
    src/HttpSysServer.cpp
    src/StaticFileHelper.h
    src/StaticFileHelper.cpp
    src/WshHttpServer.def
)

target_include_directories(WshHttpServer
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(WshHttpServer
    PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _WIN32_WINNT=0x0A00
)

if(MSVC)
    target_compile_options(WshHttpServer PRIVATE /W4 /utf-8 /EHsc)
    # Link CRT statically so WshHttpServer.dll + WshHttpServer.manifest can be copied
    # and loaded via Registration-Free COM without requiring VC++ Redistributable.
    set_property(TARGET WshHttpServer PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
elseif(MINGW)
    target_compile_options(WshHttpServer PRIVATE -Wall -Wextra)
    # Link GCC/C++ runtimes statically so cscript.exe can load WshHttpServer.dll
    # without needing mingw64\bin on PATH.
    target_link_options(WshHttpServer PRIVATE -static-libgcc -static-libstdc++ -Wl,--kill-at)
    find_library(MINGW_WINPTHREAD_STATIC NAMES libwinpthread.a)
    if(MINGW_WINPTHREAD_STATIC)
        target_link_options(WshHttpServer PRIVATE -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
    endif()
endif()

target_link_libraries(WshHttpServer
    PRIVATE
        httpapi
        ole32
        oleaut32
        advapi32
        uuid
)

set_target_properties(WshHttpServer PROPERTIES
    OUTPUT_NAME "WshHttpServer"
    PREFIX ""
)

add_custom_command(TARGET WshHttpServer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_BINARY_DIR}/WshHttpServer.manifest
        $<TARGET_FILE_DIR:WshHttpServer>/WshHttpServer.manifest
    COMMENT "Copying Registration-Free COM manifest alongside WshHttpServer.dll"
)

include(CTest)
if(BUILD_TESTING)
    add_executable(test_http_server
        tests/test_http_server.cpp
    )

    target_include_directories(test_http_server
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_compile_definitions(test_http_server
        PRIVATE
            UNICODE
            _UNICODE
            WIN32_LEAN_AND_MEAN
            NOMINMAX
            _WIN32_WINNT=0x0A00
    )

    if(MSVC)
        target_compile_options(test_http_server PRIVATE /W4 /utf-8 /EHsc)
    elseif(MINGW)
        target_compile_options(test_http_server PRIVATE -Wall -Wextra)
        target_link_options(test_http_server PRIVATE -municode -static-libgcc -static-libstdc++)
        if(MINGW_WINPTHREAD_STATIC)
            target_link_options(test_http_server PRIVATE -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
        endif()
    endif()

    target_link_libraries(test_http_server
        PRIVATE
            ole32
            oleaut32
            winhttp
            uuid
    )

    add_test(
        NAME ComHttpSysIntegrationTest
        COMMAND test_http_server $<TARGET_FILE:WshHttpServer> ${CMAKE_CURRENT_SOURCE_DIR}/examples/www
    )
endif()
