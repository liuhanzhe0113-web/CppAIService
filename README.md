# CppAIService

一个基于 C++17 的 AI 应用服务项目，集成了大模型对话、RAG、ONNX 图像识别、RabbitMQ 异步任务分发、MySQL 持久化、Redis 缓存和 Docker Compose 部署。

## 项目简介

这是我围绕 C++ 后端开发、AI 能力接入和异步任务处理持续改造的个人工程实践项目。项目以 Muduo 网络库和自定义 HTTP 服务层为基础，将用户认证、多会话聊天、图像识别、缓存、消息队列与数据库持久化整合在同一个服务中。

我在项目中重点完成了以下工作：

- 使用 RabbitMQ 分发 AI 聊天、图像识别和数据库写入任务，降低耗时操作对 HTTP 请求线程的阻塞。
- 接入阿里云百炼通义千问、百炼 RAG 应用和豆包模型，并使用策略模式与注册式工厂统一模型选择。
- 集成 ONNX Runtime、OpenCV 和 MobileNetV2，实现 ImageNet-1K 图像分类。
- 使用 MySQL 持久化用户和聊天消息，应用重启后可重新加载会话及历史记录。
- 使用 Redis 缓存认证与聊天数据，减少重复数据库查询。
- 将 API Key 移出源代码，通过本地 `.env` 注入容器，避免密钥进入 Git 和 Docker 镜像。
- 编写 C++ 端到端验收程序和 HTTP 压测工具，保存注册、登录、真实对话、异步落库及重启恢复的测试结果。

## 核心功能

- 用户注册、登录、退出与 Cookie Session 认证。
- 单用户多会话聊天、会话列表、历史查询与会话删除。
- 通义千问、豆包、百炼 RAG 等 AI 策略切换。
- 配置驱动的工具调用扩展。
- RabbitMQ 请求/应答与异步写库任务。
- MobileNetV2 ONNX 本地图像识别。
- 百度语音合成接口。
- MySQL 数据持久化与 Redis 缓存。
- Docker Compose 一键启动应用及依赖服务。
- C++17 端到端测试与并发压测。

## 技术栈

| 分类 | 技术 |
| --- | --- |
| 开发语言 | C++17 |
| 网络服务 | Muduo、自定义 HTTP Router/Middleware/Session |
| AI 接入 | DashScope 通义千问、百炼 RAG、豆包 |
| 本地推理 | ONNX Runtime、OpenCV、MobileNetV2 |
| 消息队列 | RabbitMQ、SimpleAmqpClient、rabbitmq-c |
| 数据存储 | MySQL 8.0、Redis 7.0 |
| 第三方通信 | libcurl、OpenSSL、nlohmann/json |
| 构建部署 | CMake、Docker、Docker Compose、Ubuntu 22.04 |

## 系统架构

```mermaid
flowchart LR
    Client["浏览器或 HTTP 客户端"] --> Server["C++ HTTP / ChatServer"]
    Server <--> Redis["Redis 缓存"]
    Server --> MQ["RabbitMQ"]
    MQ --> ChatWorker["AI 聊天 Worker"]
    MQ --> ImageWorker["图像识别 Worker"]
    MQ --> DBWorker["数据库写入 Worker"]
    ChatWorker --> CloudAI["通义千问 / 百炼 RAG / 豆包"]
    ImageWorker --> ONNX["ONNX Runtime + MobileNetV2"]
    DBWorker --> MySQL["MySQL"]
    MySQL --> Restore["启动时恢复会话和历史"]
    Restore --> Server
```

RabbitMQ 使用统一 JSON 任务信封：

| 队列 | 任务类型 | 处理方式 |
| --- | --- | --- |
| `ai.chat.tasks` | `ai.chat` | RPC 请求/应答，默认超时 120 秒 |
| `ai.image.tasks` | `ai.image` | RPC 请求/应答，默认超时 60 秒 |
| `database.write.tasks` | `database.write` | 聊天消息异步落库，注册写入使用 RPC |

任务队列声明为 durable，消息使用 persistent 投递，消费者成功处理后手动 ACK。更详细的任务格式见 [RabbitMQ 任务分发说明](docs/RABBITMQ_TASKS.md)。

## 快速开始

### 1. 环境要求

- Linux 或 Ubuntu 虚拟机
- Docker
- Docker Compose V2
- 可访问所配置 AI 服务的网络

### 2. 配置环境变量

在项目根目录复制示例文件：

```bash
cp .env.example .env
```

编辑 `.env`，至少填写：

```dotenv
DASHSCOPE_API_KEY=你的百炼API-Key
Knowledge_Base_ID=你的百炼RAG应用ID
```

如果需要使用豆包或百度语音，再填写对应的可选配置：

```dotenv
DOUBAO_API_KEY=
BAIDU_CLIENT_ID=
BAIDU_CLIENT_SECRET=
```

`.env` 和 `.env.save` 已被 Git 与 Docker 构建上下文忽略，不要将真实密钥写入 `.env.example`、源代码或提交记录。

### 3. 启动服务

启动方式保持为：

```bash
docker compose up -d
```

首次构建或修改 C++ 代码后，可以执行：

```bash
docker compose up -d --build
```

查看服务状态和应用日志：

```bash
docker compose ps
docker compose logs -f app
```

### 4. 访问地址

| 服务 | 默认地址或端口 |
| --- | --- |
| Web 应用 | `http://localhost:8117` |
| MySQL | `localhost:13306` |
| Redis | `localhost:16379` |
| RabbitMQ Broker | `localhost:15673` |
| RabbitMQ 管理页面 | `http://localhost:15672` |

RabbitMQ Compose 开发账号为 `chat_user`，密码为 `chat_pass`。这些是本地开发默认值，对外部署前应修改数据库和消息队列凭据，并限制相关端口的访问范围。

宿主机端口可在 `.env` 中通过 `APP_HOST_PORT`、`MYSQL_HOST_PORT`、`REDIS_HOST_PORT`、`RABBITMQ_HOST_PORT` 和 `RABBITMQ_MANAGEMENT_PORT` 覆盖。

### 5. 停止服务

```bash
docker compose down
```

该命令保留 MySQL 和 Redis 数据卷。如需同时删除本地持久化数据，可执行 `docker compose down -v`，但该操作会清空现有数据。

## 主要接口

| 方法 | 路径 | 说明 |
| --- | --- | --- |
| `GET` | `/`、`/entry` | 登录与注册入口 |
| `POST` | `/register` | 用户注册 |
| `POST` | `/login` | 用户登录并建立 Session |
| `POST` | `/user/logout` | 退出登录 |
| `GET` | `/chat` | 聊天页面 |
| `POST` | `/chat/send-new-session` | 创建会话并发送第一条消息 |
| `POST` | `/chat/send` | 在已有会话中发送消息 |
| `GET` | `/chat/sessions` | 查询当前用户会话列表 |
| `POST` | `/chat/history` | 查询指定会话历史 |
| `DELETE` | `/chat/session` | 删除指定会话 |
| `POST` | `/chat/tts` | 语音合成 |
| `GET` | `/upload` | 图像识别页面 |
| `POST` | `/upload/send` | 提交 Base64 图像识别任务 |

除登录、注册和静态入口外，业务接口需要有效的登录 Session。

## 测试与验证

### 端到端验收

在 Ubuntu 项目根目录运行：

```bash
chmod +x tests/e2e/run_chat_persistence_e2e.sh
./tests/e2e/run_chat_persistence_e2e.sh
```

测试会自动完成以下链路：

```text
Docker Compose 启动
→ 注册并验证 MySQL 用户记录
→ 登录并获取 Session Cookie
→ 通过 RabbitMQ 完成真实 AI 对话
→ 验证问题和回答异步写入 MySQL
→ 重启应用并清理 Redis 认证缓存
→ 重新登录并从 MySQL 恢复会话及历史
→ 清理测试数据
```

最近一次本地验收中，以上 14 个检查项全部通过。测试脚本和输出格式见 [端到端测试说明](tests/e2e/README.md)。

### C++ HTTP 压测

项目提供基于 C++17 和 libcurl 的 `http_load_test`。默认对只读接口 `GET /entry` 进行 2 秒预热，并依次执行 1、10、25、50 并发测试。

最近一次 Ubuntu 虚拟机本地测试结果：

| 并发 | 请求数 | RPS | 错误率 | 平均延迟 | P95 | P99 |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 26,932 | 2,693.142 | 0.0% | 0.369 ms | 0.586 ms | 0.916 ms |
| 10 | 135,105 | 13,509.151 | 0.0% | 0.737 ms | 1.354 ms | 1.910 ms |
| 25 | 142,977 | 14,294.133 | 0.0% | 1.745 ms | 3.399 ms | 4.596 ms |
| 50 | 154,429 | 15,435.538 | 0.0% | 3.234 ms | 6.285 ms | 8.696 ms |

该数据只代表本地虚拟机环境下的只读 HTTP 入口性能，不代表外部大模型接口或数据库写入吞吐量。编译、运行和固定结果文件说明见 [C++ 压测文档](tests/performance/README.md)。

## 项目结构

```text
CppAIService/
├── AIApps/ChatServer/       # 聊天业务、AI 策略、Handler 和前端资源
├── HttpServer/              # HTTP、路由、中间件、Session、Redis 与数据库工具
├── docker/mysql/            # MySQL 初始化脚本
├── docs/                    # RabbitMQ 等设计说明
├── models/mobilenetv2/      # ONNX 模型与 ImageNet 标签
├── tests/e2e/               # C++ 端到端验收测试
├── tests/performance/       # C++ HTTP 压测工具
├── CMakeLists.txt           # CMake 构建配置
├── Dockerfile               # 应用构建镜像
└── docker-compose.yaml      # 应用及基础设施编排
```

## 安全说明

- 真实 API Key 只保存在本地 `.env` 中。
- 如果密钥曾进入提交历史或公开页面，应立即在供应商控制台撤销并重新生成。
- Compose 文件中的数据库与 RabbitMQ 密码仅用于本地开发，生产部署必须替换。
- 不建议将 MySQL、Redis 和 RabbitMQ Broker 端口直接暴露到公网。

## License

许可证信息见 [LICENSE](LICENSE)。
