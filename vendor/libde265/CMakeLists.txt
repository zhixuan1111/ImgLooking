# vendor/libde265 — 从 libde265 1.1.3（LGPL-3.0）裁剪出的静态解码库
# 只保留核心解码源码：不带 SIMD（x86/ 目录不编，走 fallback 标量实现）、
# 不带 visualize / image-io（仅供官方工具 dec265/sherlock265 使用）。
# 上游源码：https://github.com/strukturag/libde265
cmake_minimum_required(VERSION 3.16)

add_library(de265 STATIC
    alloc_pool.cc
    bitstream.cc
    cabac.cc
    contextmodel.cc
    de265.cc
    deblock.cc
    decctx.cc
    dpb.cc
    fallback-dct.cc
    fallback-deblk.cc
    fallback-intrapred.cc
    fallback-motion.cc
    fallback.cc
    image.cc
    intrapred.cc
    md5.cc
    motion.cc
    nal-parser.cc
    nal.cc
    pps.cc
    quality.cc
    refpic.cc
    sao.cc
    scan.cc
    sei.cc
    slice.cc
    sps.cc
    threads.cc
    transform.cc
    util.cc
    vps.cc
    vui.cc
)

target_compile_features(de265 PRIVATE cxx_std_17)

# 静态链接：de265.h 里靠这个宏关掉 dllexport/dllimport
target_compile_definitions(de265 PUBLIC LIBDE265_STATIC_BUILD)

# 上游源码的 include 写法是 "libde265/xxx.h"，所以包含 vendor/ 这一层
target_include_directories(de265 PUBLIC "${CMAKE_SOURCE_DIR}/vendor")

# MinGW 下有些源码用了匿名联合/旧式写法，关掉无关警告
if(MINGW)
    target_compile_options(de265 PRIVATE -w)
endif()
