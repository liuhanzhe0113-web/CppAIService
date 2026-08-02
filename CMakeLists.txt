cmake_minimum_required(VERSION 3.10)
project(http_server)

# 设置 C++ 标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 查找 OpenSSL、CURL 和 hiredis
find_package(OpenSSL REQUIRED)
find_package(CURL REQUIRED)
find_package(hiredis QUIET)  # Redis 客户端库

# 添加头文件路径
include_directories(
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/HttpServer/include
    ${PROJECT_SOURCE_DIR}/AIApps/ChatServer/include
    /usr/include/mysql-cppconn-8
    /usr/include/mysql
    ${OPENSSL_INCLUDE_DIR}
    ${CURL_INCLUDE_DIRS}
    /usr/include/opencv4          # OpenCV 头文件路径
    /usr/local/include            # SimpleAmqpClient & ONNX Runtime
    ${HIREDIS_INCLUDE_DIR}        # Redis hiredis 头文件路径
)

# 查找必要的库
find_library(MYSQLCPPCONN_LIBRARY
    NAMES mysqlcppconn mysqlcppconn8
    PATHS /usr/lib /usr/lib64 /usr/local/lib
)

find_library(ONNXRUNTIME_LIBRARY
    NAMES onnxruntime
    PATHS /usr/lib /usr/lib64 /usr/local/lib
)

find_library(SIMPLEAMQPCLIENT_LIBRARY
    NAMES SimpleAmqpClient
    PATHS /usr/lib /usr/lib64 /usr/local/lib
)

if(NOT ONNXRUNTIME_LIBRARY)
    message(FATAL_ERROR "ONNX Runtime library was not found")
endif()

if(NOT SIMPLEAMQPCLIENT_LIBRARY)
    message(FATAL_ERROR "SimpleAmqpClient library was not found")
endif()

# 添加源文件
file(GLOB_RECURSE HTTP_SERVER_SRC
    "${PROJECT_SOURCE_DIR}/HttpServer/src/*.cpp"
)

file(GLOB_RECURSE GOMOKU_SERVER_SRC
    "${PROJECT_SOURCE_DIR}/AIApps/ChatServer/src/*.cpp"
)

# 主程序文件
set(MAIN_SRC "${PROJECT_SOURCE_DIR}/AIApps/ChatServer/src/main.cpp")

# 添加可执行文件
add_executable(http_server
    ${MAIN_SRC}
    ${HTTP_SERVER_SRC}
    ${GOMOKU_SERVER_SRC}
)

# 链接库
target_link_libraries(http_server
    pthread
    muduo_net
    muduo_base
    mysqlcppconn
    mysqlclient
    ssl
    crypto
    ${CURL_LIBRARIES}
    ${OPENCV4_LIBRARIES}
    /usr/lib/x86_64-linux-gnu/libopencv_core.so
    /usr/lib/x86_64-linux-gnu/libopencv_imgproc.so
    /usr/lib/x86_64-linux-gnu/libopencv_highgui.so
    /usr/lib/x86_64-linux-gnu/libopencv_imgcodecs.so
    /usr/lib/x86_64-linux-gnu/libopencv_videoio.so
    /usr/lib/x86_64-linux-gnu/libopencv_dnn.so

    ${ONNXRUNTIME_LIBRARY}        # 自动查找的 ONNX Runtime 库

    ${SIMPLEAMQPCLIENT_LIBRARY}
    rabbitmq
    hiredis                     # Redis hiredis 库
)

# 如果库不在默认路径，添加链接目录
link_directories(/usr/local/lib)

# 打印调试信息
message(STATUS "Include directories:")
get_property(dirs DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY INCLUDE_DIRECTORIES)
foreach(dir ${dirs})
    message(STATUS "  ${dir}")
endforeach()

message(STATUS "ONNX Runtime library: ${ONNXRUNTIME_LIBRARY}")
message(STATUS "SimpleAmqpClient library: ${SIMPLEAMQPCLIENT_LIBRARY}")
message(STATUS "Main source file: ${MAIN_SRC}")
message(STATUS "HTTP Server sources: ${HTTP_SERVER_SRC}")
message(STATUS "Gomoku Server sources: ${GOMOKU_SERVER_SRC}")

# 独立的 C++ HTTP 压测工具，仅使用项目已有的 libcurl。
option(BUILD_HTTP_LOAD_TEST "Build the C++ HTTP load-test tool" ON)
if(BUILD_HTTP_LOAD_TEST)
    find_package(Threads REQUIRED)
    add_executable(http_load_test
        ${PROJECT_SOURCE_DIR}/tests/performance/http_load_test.cpp
    )
    target_link_libraries(http_load_test
        PRIVATE
        Threads::Threads
        ${CURL_LIBRARIES}
    )
endif()

# 注册、登录、真实对话、数据库落库与重启恢复端到端验收工具。
option(BUILD_CHAT_PERSISTENCE_E2E "Build the chat persistence E2E test" ON)
if(BUILD_CHAT_PERSISTENCE_E2E)
    add_executable(chat_persistence_e2e
        ${PROJECT_SOURCE_DIR}/tests/e2e/chat_persistence_e2e.cpp
    )
    target_link_libraries(chat_persistence_e2e
        PRIVATE
        ${CURL_LIBRARIES}
        mysqlclient
        hiredis
    )
endif()
