cmake_minimum_required(VERSION 3.16)

project(ImgLooking VERSION 0.33.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# merman 原生渲染的 C ABI 头（third_party/merman/merman.h，与 DLL 版本绑定）
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/third_party/merman")
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

find_package(Qt5 5.15 REQUIRED COMPONENTS Core Gui Widgets Svg Network)

# 版本号单一来源：改上面 project(VERSION x.y.z) 即可，
# src/core/version.h 由模板生成（exe 属性、关于对话框都读它）
configure_file(src/core/version.h.in "${CMAKE_CURRENT_SOURCE_DIR}/src/core/version.h" @ONLY)

# libde265（vendor 静态库）：H.265 裸 I 帧解码，不依赖系统 HEVC 扩展
add_subdirectory(vendor/libde265)

file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.h"
)
file(GLOB_RECURSE UI_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/*.h"
)

add_executable(ImgLooking WIN32
    src/main.cpp
    ${CORE_SOURCES}
    ${UI_SOURCES}
    resources/app.qrc
)

if(WIN32)
    enable_language(RC)
    configure_file(resources/app.rc.in app.rc)
    target_sources(ImgLooking PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
endif()

target_include_directories(ImgLooking PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(ImgLooking PRIVATE Qt5::Core Qt5::Gui Qt5::Widgets)
if(WIN32)
    target_link_libraries(ImgLooking PRIVATE Qt5::WinMain)
endif()

# 核心层自测（控制台，不依赖 Widgets）

add_executable(core_test tools/core_test.cpp ${CORE_SOURCES})
target_include_directories(core_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(core_test PRIVATE Qt5::Core Qt5::Gui)

# Mermaid 渲染验证 / 计时：原生（merman）与旧路径（mmdc / Node 服务）对比
add_executable(mermaid_test tools/mermaid_test.cpp ${CORE_SOURCES})
target_include_directories(mermaid_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(mermaid_test PRIVATE Qt5::Core Qt5::Gui)

# binview 核心层自测：格式识别与各 parser 的字段/诊断
add_executable(binview_test tools/binview_test.cpp ${CORE_SOURCES})
target_include_directories(binview_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(binview_test PRIVATE Qt5::Core Qt5::Gui)


# UI 自测：无头模式截图核对
add_executable(ui_test tools/ui_test.cpp ${CORE_SOURCES} ${UI_SOURCES} resources/app.qrc)
target_include_directories(ui_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(ui_test PRIVATE Qt5::Core Qt5::Gui Qt5::Widgets)
# 只在测试目标里打开 ai::Session 的后端注入，用来在不联网的情况下测
# 成功 / 失败 / 取消 / 切图归属（正式程序不含该入口）
target_compile_definitions(ui_test PRIVATE IMGLOOKING_TEST_HOOKS)

# 性能基准：拆解加载耗时
add_executable(bench tools/bench.cpp ${CORE_SOURCES})
target_include_directories(bench PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(bench PRIVATE Qt5::Core Qt5::Gui)

# 端到端加载耗时
add_executable(loadtime tools/loadtime.cpp ${CORE_SOURCES} ${UI_SOURCES} resources/app.qrc)
target_include_directories(loadtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(loadtime PRIVATE Qt5::Core Qt5::Gui Qt5::Widgets)

# 回归测试：格式转换对话框（构造 + 逐项切换）
add_executable(convertcheck tools/convertcheck.cpp ${CORE_SOURCES} ${UI_SOURCES} resources/app.qrc)
target_include_directories(convertcheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(convertcheck PRIVATE Qt5::Core Qt5::Gui Qt5::Widgets)

# 回归测试：SVG 显示与转换
add_executable(svgcheck tools/svgcheck.cpp ${CORE_SOURCES})
target_include_directories(svgcheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(svgcheck PRIVATE Qt5::Core Qt5::Gui Qt5::Widgets)

# 实证测试：纯白图片放大后画面有无缝隙/分界
add_executable(gridtest tools/gridtest.cpp ${CORE_SOURCES} ${UI_SOURCES} resources/app.qrc)
target_include_directories(gridtest PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(gridtest PRIVATE Qt5::Core Qt5::Gui Qt5::Widgets)

# 图标生成器（一次性工具，产出 resources/app.ico）
add_executable(makeicon tools/makeicon.cpp)
target_link_libraries(makeicon PRIVATE Qt5::Core Qt5::Gui)

# SVG：显示用 QSvgRenderer 栅格化，导出用 QSvgGenerator
foreach(t ImgLooking core_test ui_test bench loadtime convertcheck svgcheck gridtest
        lanshare_test webupload_test mermaid_test binview_test)
    if(TARGET ${t})
        target_link_libraries(${t} PRIVATE Qt5::Svg)
    endif()
endforeach()

# 局域网传图（core/lanshare 在 CORE_SOURCES 里，所有编它的目标都要 Network；
# lanshare_test 定义在 Svg foreach 之后，这里一并补上 Svg）
foreach(t ImgLooking core_test ui_test bench loadtime convertcheck svgcheck gridtest
        lanshare_test webupload_test mermaid_test binview_test)
    if(TARGET ${t})
        target_link_libraries(${t} PRIVATE Qt5::Network)
    endif()
endforeach()
# 局域网传图回环测试（真 socket：本机发 → 本机收 → 校验落盘）
add_executable(lanshare_test tools/lanshare_test.cpp ${CORE_SOURCES})
target_include_directories(lanshare_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(lanshare_test PRIVATE Qt5::Core Qt5::Gui Qt5::Network Qt5::Svg)
# 跨设备上传回环测试（HTTP 两阶段 + QR 编码器）
add_executable(webupload_test tools/webupload_test.cpp ${CORE_SOURCES})
target_include_directories(webupload_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(webupload_test PRIVATE Qt5::Core Qt5::Gui Qt5::Network Qt5::Svg)

# WIC（HEIF 解码 / 导出）+ Media Foundation（H.264 I 帧解码）
# shell32：文件关联的 SHChangeNotify（注册表本身走 QSettings，不需要 advapi32 显式链接）
# advapi32：AI API Key 的 DPAPI 加密（CryptProtectData 在 crypt32，历史注释有误）
if(WIN32)
    foreach(t ImgLooking core_test ui_test bench loadtime convertcheck svgcheck gridtest
            lanshare_test webupload_test mermaid_test binview_test)
        if(TARGET ${t})
            target_link_libraries(${t} PRIVATE windowscodecs shlwapi mfplat mfuuid de265 shell32 crypt32)
        endif()
    endforeach()
endif()
