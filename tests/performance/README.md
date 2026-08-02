# CppAIService C++ HTTP 压测

该目录提供一个 C++17 压测程序，使用项目已有的 libcurl。默认压测只读接口
`GET /entry`，避免创建用户、写入聊天记录或触发外部 AI 调用。

## 编译与运行

推荐在虚拟机中使用项目现有 Docker 构建环境：

```bash
docker compose build app
mkdir -p tests/performance/results
docker run --rm --network host \
  --user "$(id -u):$(id -g)" \
  --workdir /app \
  --volume "$PWD/tests/performance/results:/app/tests/performance/results" \
  cppaiservice-main-1-app:latest \
  ./out/build/x64-Debug/http_load_test \
  --base-url http://127.0.0.1:8117
```

该方式会将容器生成的结果直接保存到虚拟机项目的固定结果目录，并保持当前
`ubuntu` 用户对文件的所有权。

如果主机已经安装项目的 C++ 构建依赖，也可以直接编译独立压测目标：

```bash
cmake -S . -B out/build/x64-Debug
cmake --build out/build/x64-Debug --target http_load_test -j
```

从虚拟机项目根目录执行：

```bash
./out/build/x64-Debug/http_load_test \
  --base-url http://127.0.0.1:8117
```

如果压测程序运行在 Windows 主机，则将地址改为
`http://192.168.226.133:8117`。

默认执行 2 秒预热，然后依次执行 `1`、`10`、`25`、`50` 并发，每档持续
10 秒。可以显式调整：

```bash
./out/build/x64-Debug/http_load_test \
  --base-url http://127.0.0.1:8117 \
  --concurrency 1,20,50,100 \
  --duration 15
```

## 固定结果文件

每次运行会覆盖以下固定文件：

- `results/http_load_latest.json`：机器可读汇总数据。
- `results/http_load_requests_latest.csv`：每个请求的原始数据，可直接用 Excel 打开。
- `results/http_load_latest.md`：便于人工阅读的结果表。

延迟包含压测程序到服务端之间的网络耗时。CSV 使用 UTF-8 BOM，便于 Windows
Excel 正确识别字段内容。
