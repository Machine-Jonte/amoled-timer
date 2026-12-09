cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# The Waveshare BSP and its LVGL adapter warn on format strings and attributes.
add_compile_options(-Wno-format -Wno-error=attributes)
project(amoled-timer)
