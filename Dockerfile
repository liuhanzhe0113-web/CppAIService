# 使用已配置好开发环境的基础镜像
FROM ubuntu:22.04

# 设置非交互式安装
ENV DEBIAN_FRONTEND=noninteractive

# 设置工作目录
WORKDIR /app

# 添加阿里云镜像源（加速下载）
RUN sed -i 's/archive.ubuntu.com/mirrors.aliyun.com/g' /etc/apt/sources.list && \
    sed -i 's/security.ubuntu.com/mirrors.aliyun.com/g' /etc/apt/sources.list

# 更新并安装所有依赖
RUN apt-get update && apt-get install -y \
    build-essential \
    cmake \
    git \
    wget \
    ca-certificates \
    unzip \
    libboost-all-dev \
    libmysqlcppconn-dev \
    libmysqlclient-dev \
    libhiredis-dev \
    libcurl4-openssl-dev \
    libssl-dev \
    libopencv-dev \
    librabbitmq-dev \
    libevent-dev \
    && rm -rf /var/lib/apt/lists/*

# JSON task envelopes and the existing HTTP JSON helpers use nlohmann/json.
# Keep this in a separate layer so the large native dependency layer remains
# cacheable when this header-only dependency changes.
RUN apt-get update && apt-get install -y \
    nlohmann-json3-dev \
    && rm -rf /var/lib/apt/lists/*

# 安装 Muduo 库。使用源码归档，避免受 Git 智能协议偶发断流影响。
RUN wget --tries=5 --timeout=30 -O /tmp/muduo.tar.gz \
        https://codeload.github.com/chenshuo/muduo/tar.gz/refs/heads/master \
    && mkdir -p /tmp/muduo \
    && tar -xzf /tmp/muduo.tar.gz --strip-components=1 -C /tmp/muduo \
    && cd /tmp/muduo && mkdir -p build && cd build \
    && cmake .. \
        -DCMAKE_BUILD_TYPE=Release \
        -DMUDUO_BUILD_EXAMPLES=OFF \
    && make -j$(nproc) && make install \
    && cd / && rm -rf /tmp/muduo /tmp/muduo.tar.gz

# 安装 RabbitMQ C++ 客户端封装
RUN wget --tries=5 --timeout=30 -O /tmp/SimpleAmqpClient.tar.gz \
        https://codeload.github.com/alanxz/SimpleAmqpClient/tar.gz/refs/tags/v2.4.0 \
    && mkdir -p /tmp/SimpleAmqpClient \
    && tar -xzf /tmp/SimpleAmqpClient.tar.gz \
        --strip-components=1 -C /tmp/SimpleAmqpClient \
    && cmake -S /tmp/SimpleAmqpClient -B /tmp/SimpleAmqpClient/build \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=ON \
    && cmake --build /tmp/SimpleAmqpClient/build -j$(nproc) \
    && cmake --install /tmp/SimpleAmqpClient/build \
    && rm -rf /tmp/SimpleAmqpClient /tmp/SimpleAmqpClient.tar.gz

# 安装 ONNX Runtime C/C++ 运行时
ARG ONNXRUNTIME_VERSION=1.14.1
RUN wget -q --tries=5 --timeout=30 \
    "https://github.com/microsoft/onnxruntime/releases/download/v${ONNXRUNTIME_VERSION}/onnxruntime-linux-x64-${ONNXRUNTIME_VERSION}.tgz" \
    && tar -xzf "onnxruntime-linux-x64-${ONNXRUNTIME_VERSION}.tgz" \
    && cp -r "onnxruntime-linux-x64-${ONNXRUNTIME_VERSION}/include/." /usr/local/include/ \
    && cp -a "onnxruntime-linux-x64-${ONNXRUNTIME_VERSION}/lib/." /usr/local/lib/ \
    && rm -rf "onnxruntime-linux-x64-${ONNXRUNTIME_VERSION}" \
        "onnxruntime-linux-x64-${ONNXRUNTIME_VERSION}.tgz"

# 复制项目文件
COPY . .

# 创建构建目录并编译
RUN mkdir -p out/build/x64-Debug \
    && cd out/build/x64-Debug \
    && cmake ../../../ \
    && make -j$(nproc)

# 更新动态链接库缓存
RUN ldconfig

# 暴露端口
EXPOSE 8117

# 设置环境变量
ENV LD_LIBRARY_PATH=/usr/local/lib

# 启动命令
WORKDIR /app/out/build/x64-Debug
CMD ["./http_server", "-p", "8117"]
