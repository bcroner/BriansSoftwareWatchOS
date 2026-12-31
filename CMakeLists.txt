# cmake -S . -B cmake-build && cmake --build cmake-build
cmake_minimum_required(VERSION 3.20)
if(NOT CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/cmake/aarch64.cmake")
endif()
project(BriansSoftwareWatchOS VERSION 1.0.0 LANGUAGES C ASM)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/deps/BriansSoftwareNet/src/bs_net.c")
    message(FATAL_ERROR "Missing submodule. Run: git submodule update --init")
endif()

add_executable(bwatchos.elf
    kernel/boot.S
    kernel/kernel.c
    kernel/platform.c
    kernel/libc.c
    kernel/timeutil.c
    kernel/ramfb.c
    kernel/virtio_kbd.c
    kernel/virtio_net.c
    ui/companion.c
    ui/watch_shell.c
    deps/BriansSoftwareNet/src/bs_net.c
)

target_include_directories(bwatchos.elf PRIVATE kernel ui deps/BriansSoftwareNet/include)

# Keep in step with scripts/build_watch_image.sh, which explains the -m flags.
target_compile_options(bwatchos.elf PRIVATE
    -O2 -g -Wall -Wextra
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie
    -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns
    -mstrict-align -mgeneral-regs-only
)

target_link_options(bwatchos.elf PRIVATE
    -nostdlib -static -no-pie
    -T ${CMAKE_SOURCE_DIR}/kernel/linker.ld
    -Wl,--no-warn-rwx-segments -Wl,--build-id=none
)
set_target_properties(bwatchos.elf PROPERTIES LINK_DEPENDS ${CMAKE_SOURCE_DIR}/kernel/linker.ld)

add_custom_command(TARGET bwatchos.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:bwatchos.elf> bwatchos.bin)
