# Picks the first ARM64 cross-compiler on PATH.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
find_program(BWATCH_CC NAMES aarch64-elf-gcc aarch64-none-elf-gcc aarch64-linux-gnu-gcc REQUIRED)
set(CMAKE_C_COMPILER "${BWATCH_CC}")
set(CMAKE_ASM_COMPILER "${BWATCH_CC}")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
