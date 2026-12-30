cmake_minimum_required(VERSION 3.20)
project(BriansSoftwareWatchOS VERSION 0.1.0 LANGUAGES C ASM)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_executable(bwatchos.elf
    kernel/boot.S
    kernel/kernel.c
    ui/watch_shell.c
)

target_include_directories(bwatchos.elf PRIVATE
    ${CMAKE_SOURCE_DIR}/kernel
    ${CMAKE_SOURCE_DIR}/ui
)

target_compile_options(bwatchos.elf PRIVATE
    -ffreestanding
    -fno-builtin
    -fno-stack-protector
    -Wall
    -Wextra
)

target_link_options(bwatchos.elf PRIVATE
    -nostdlib
    -T ${CMAKE_SOURCE_DIR}/kernel/linker.ld
)
