cmake_minimum_required(VERSION 3.14)

project(miniblobstore VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(miniblobstore_lib
    src/ClusterConfig.cpp
    src/DistributedClient.cpp
    src/KvStore.cpp
    src/TcpClient.cpp
)

target_include_directories(miniblobstore_lib
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)

target_compile_options(miniblobstore_lib
    PRIVATE
        -Wall
        -Wextra
        -Werror
)

add_executable(miniblobstore
    src/main.cpp
)

target_link_libraries(miniblobstore
    PRIVATE
        miniblobstore_lib
)

target_compile_options(miniblobstore
    PRIVATE
        -Wall
        -Wextra
        -Werror
)

add_executable(storage_node
    src/storage_node.cpp
)

target_link_libraries(storage_node
    PRIVATE
        miniblobstore_lib
)

target_compile_options(storage_node
    PRIVATE
        -Wall
        -Wextra
        -Werror
)

add_executable(distributed_cli
    src/distributed_cli.cpp
)

target_link_libraries(distributed_cli
    PRIVATE
        miniblobstore_lib
)

target_compile_options(distributed_cli
    PRIVATE
        -Wall
        -Wextra
        -Werror
)

enable_testing()

add_executable(kvstore_tests
    tests/KvStoreTests.cpp
)

target_link_libraries(kvstore_tests
    PRIVATE
        miniblobstore_lib
)

target_compile_options(kvstore_tests
    PRIVATE
        -Wall
        -Wextra
        -Werror
)

add_test(NAME kvstore_tests COMMAND kvstore_tests)

add_executable(distributed_tests
    tests/DistributedTests.cpp
)

target_link_libraries(distributed_tests
    PRIVATE
        miniblobstore_lib
)

target_compile_options(distributed_tests
    PRIVATE
        -Wall
        -Wextra
        -Werror
)

add_test(NAME distributed_tests COMMAND distributed_tests)
