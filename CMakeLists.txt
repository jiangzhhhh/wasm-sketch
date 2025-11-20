cmake_minimum_required(VERSION 3.20)
project(wasm)


# 将add.c编译为wasm模块，并输出到build/add.wasm(编译为模块)
# 使用 --no-entry 表示没有入口点（main函数），适合库代码片段
add_custom_target(add_wasm ALL
    COMMAND emcc add.c -o build/add.wasm -sSIDE_MODULE=1 -O2
    COMMAND wasm-objdump -d build/add.wasm > build/add.wat
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
)

add_executable(run-wasm wasm.c)

add_custom_target(run-test ALL
    DEPENDS run-wasm
    COMMAND $<TARGET_FILE:run-wasm>
)