# 使用 Ubuntu 22.04 作为基础镜像
FROM ubuntu:22.04

# 设置非交互式安装
ENV DEBIAN_FRONTEND=noninteractive

# 设置工作目录
WORKDIR /app

# 更新并安装所有依赖
RUN apt-get update && apt-get install -y \
    # 基础工具
    build-essential \
    cmake \
    git \
    wget \
    unzip \
    # Boost 库
    libboost-all-dev \
    # MySQL 客户端
    libmysqlcppconn-dev \
    libmysqlclient-dev \
    # Redis 客户端
    libhiredis-dev \
    # CURL
    libcurl4-openssl-dev \
    # OpenSSL
    libssl-dev \
    # OpenCV
    libopencv-dev \
    # RabbitMQ
    librabbitmq-dev \
    # Muduo 依赖
    libevent-dev \
    # 清理缓存
    && rm -rf /var/lib/apt/lists/*

# 安装 Muduo 库
RUN git clone https://github.com/chenshuo/muduo.git /tmp/muduo \
    && cd /tmp/muduo \
    && mkdir -p build \
    && cd build \
    && cmake .. \
    && make -j$(nproc) \
    && make install \
    && cd / \
    && rm -rf /tmp/muduo

# 安装 ONNX Runtime（如果需要）
RUN wget -q https://github.com/microsoft/onnxruntime/releases/download/v1.14.1/onnxruntime-linux-x64-1.14.1.tgz \
    && tar -xzf onnxruntime-linux-x64-1.14.1.tgz \
    && cp -r onnxruntime-linux-x64-1.14.1/include/* /usr/local/include/ \
    && cp onnxruntime-linux-x64-1.14.1/lib/libonnxruntime.so /usr/local/lib/ \
    && rm -rf onnxruntime-linux-x64-1.14.1*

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
ENV LD_LIBRARY_PATH=/usr/local/lib:$LD_LIBRARY_PATH

# 启动命令
CMD ["./http_server", "-p", "8117"]