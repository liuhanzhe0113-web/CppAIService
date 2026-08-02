#include "../include/handlers/ChatLoginHandler.h"
#include "../include/handlers/ChatRegisterHandler.h"
#include "../include/handlers/ChatLogoutHandler.h"
#include"../include/handlers/ChatHandler.h"
#include"../include/handlers/ChatEntryHandler.h"
#include"../include/handlers/ChatSendHandler.h"
#include"../include/handlers/AIMenuHandler.h"
#include"../include/handlers/AIUploadSendHandler.h"
#include"../include/handlers/AIUploadHandler.h"
#include"../include/handlers/ChatHistoryHandler.h"


#include"../include/handlers/ChatCreateAndSendHandler.h"
#include"../include/handlers/ChatSessionsHandler.h"
#include"../include/handlers/ChatSpeechHandler.h"
#include"../include/handlers/ChatDeleteSessionHandler.h"

#include "../include/ChatServer.h"
#include "../../../HttpServer/include/http/HttpRequest.h"
#include "../../../HttpServer/include/http/HttpResponse.h"
#include "../../../HttpServer/include/http/HttpServer.h"
#include "../../../HttpServer/include/utils/RedisUtil.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>



using namespace http;

namespace {

std::string ResolveImageAssetPath(const char* environmentVariable,
    const std::filesystem::path& repositoryRelativePath)
{
    if (const char* configuredPath = std::getenv(environmentVariable)) {
        return configuredPath;
    }

    const std::filesystem::path buildDirectoryPath =
        std::filesystem::path("../../..") / repositoryRelativePath;
    if (std::filesystem::exists(buildDirectoryPath)) {
        return buildDirectoryPath.string();
    }
    return repositoryRelativePath.string();
}

std::string GetEnvironment(
    const char* name,
    const std::string& fallback)
{
    if (const char* value = std::getenv(name)) {
        if (*value != '\0') {
            return value;
        }
    }
    return fallback;
}

}  // namespace


ChatServer::ChatServer(int port,
    const std::string& name,
    muduo::net::TcpServer::Option option)
    : httpServer_(port, name, option)
{
    initialize();
}

void ChatServer::initialize() {
    std::cout << "ChatServer initialize start  ! " << std::endl;
    const std::string databaseHost =
        GetEnvironment("DB_HOST", "127.0.0.1");
    const std::string databasePort =
        GetEnvironment("DB_PORT", "3306");
    http::MysqlUtil::init(
        "tcp://" + databaseHost + ":" + databasePort,
        GetEnvironment("DB_USER", "root"),
        GetEnvironment("DB_PASSWORD", "123456"),
        GetEnvironment("DB_NAME", "ChatHttpServer"),
        10);

    initializeSession();

    initializeMiddleware();

    initializeRouter();
}

void ChatServer::initChatMessage() {

    std::cout << "initChatMessage start ! " << std::endl;
    
    // 尝试从 Redis 缓存读取聊天历史
    bool cacheHit = false;
    
    try {
        if (http::RedisUtil::getInstance().isAvailable()) {
            std::cout << "[ChatServer] Trying to load chat history from Redis cache..." << std::endl;
            // 注意：这里可以添加从 Redis 加载的逻辑
            // 但由于聊天历史较大，我们选择从 MySQL 读取，Redis 用于增量缓存
        }
    } catch (const std::exception& e) {
        std::cerr << "[ChatServer] Redis cache read error: " << e.what() << std::endl;
    }
    
    // 从 MySQL 读取聊天历史
    readDataFromMySQL();
    std::cout << "initChatMessage success ! " << std::endl;
}

json ChatServer::processChatTask(const json& task) {
    if (task.value("task_type", "") != "ai.chat") {
        throw std::invalid_argument("Unexpected task type for chat worker");
    }

    const json& payload = task.at("payload");
    const int userId = payload.at("user_id").get<int>();
    const std::string username = payload.at("username").get<std::string>();
    const std::string sessionId = payload.at("session_id").get<std::string>();
    const std::string question = payload.at("question").get<std::string>();
    const std::string modelType = payload.value("model_type", "1");
    const bool newSession = payload.value("new_session", false);

    if (sessionId.empty() || question.empty()) {
        throw std::invalid_argument("session_id and question are required");
    }

    std::shared_ptr<AIHelper> helper;
    {
        std::lock_guard<std::mutex> lock(mutexForChatInformation);
        auto& userSessions = chatInformation[userId];
        auto iterator = userSessions.find(sessionId);
        if (iterator == userSessions.end()) {
            iterator = userSessions.emplace(
                sessionId, std::make_shared<AIHelper>()).first;
        }
        helper = iterator->second;
    }

    if (newSession) {
        std::lock_guard<std::mutex> lock(mutexForSessionsId);
        auto& sessions = sessionsIdsMap[userId];
        if (std::find(sessions.begin(), sessions.end(), sessionId)
            == sessions.end()) {
            sessions.push_back(sessionId);
        }
    }

    const std::string answer = helper->chat(
        userId, username, sessionId, question, modelType);

    json response;
    response["success"] = true;
    response["Information"] = answer;
    response["sessionId"] = sessionId;
    return response;
}

json ChatServer::processImageTask(const json& task) {
    if (task.value("task_type", "") != "ai.image") {
        throw std::invalid_argument("Unexpected task type for image worker");
    }

    const json& payload = task.at("payload");
    const int userId = payload.at("user_id").get<int>();
    const std::string imageBase64 =
        payload.at("image_base64").get<std::string>();
    if (imageBase64.empty()) {
        throw std::invalid_argument("image_base64 is required");
    }

    constexpr size_t kMaximumBase64ImageBytes = 16 * 1024 * 1024;
    if (imageBase64.size() > kMaximumBase64ImageBytes) {
        throw std::invalid_argument("Image payload exceeds 16 MiB limit");
    }

    const std::string modelPath = ResolveImageAssetPath(
        "IMAGE_MODEL_PATH", "models/mobilenetv2/mobilenetv2-12.onnx");
    const std::string labelPath = ResolveImageAssetPath(
        "IMAGE_LABEL_PATH", "models/mobilenetv2/imagenet_classes.txt");
    if (!std::filesystem::exists(modelPath)
        || !std::filesystem::exists(labelPath)) {
        throw std::runtime_error(
            "Image model or ImageNet label file is missing");
    }

    std::shared_ptr<ImageRecognizer> recognizer;
    {
        std::lock_guard<std::mutex> lock(mutexForImageRecognizerMap);
        auto iterator = ImageRecognizerMap.find(userId);
        if (iterator == ImageRecognizerMap.end() || !iterator->second) {
            recognizer = std::make_shared<ImageRecognizer>(
                modelPath, labelPath);
            ImageRecognizerMap[userId] = recognizer;
        } else {
            recognizer = iterator->second;
        }
    }

    const std::string decodedData = base64_decode(imageBase64);
    const std::vector<unsigned char> imageData(
        decodedData.begin(), decodedData.end());
    const ImagePrediction prediction =
        recognizer->PredictDetailedFromBuffer(imageData);

    json response;
    response["success"] = true;
    response["class_name"] = prediction.label;
    response["confidence"] = prediction.confidence;
    response["filename"] = payload.value("filename", "");
    return response;
}

void ChatServer::readDataFromMySQL() {


    std::string sql = "SELECT id, username,session_id, is_user, content, ts FROM chat_message ORDER BY ts ASC, id ASC";

    sql::ResultSet* res;
    try {
        res = mysqlUtil_.executeQuery(sql);
    }
    catch (const std::exception& e) {
        std::cerr << "MySQL query failed: " << e.what() << std::endl;
        return;
    }

    while (res->next()) {
        long long user_id = 0;
        std::string session_id ;  
        std::string username, content;
        long long ts = 0;
        int is_user = 1;

        try {
            user_id    = res->getInt64("id");       
            session_id = res->getString("session_id");  
            username   = res->getString("username");
            content    = res->getString("content");
            ts         = res->getInt64("ts");
            is_user    = res->getInt("is_user");
        }
        catch (const std::exception& e) {
            std::cerr << "Failed to read row: " << e.what() << std::endl;
            continue; 
        }

        auto& userSessions = chatInformation[user_id];

        std::shared_ptr<AIHelper> helper;
        auto itSession = userSessions.find(session_id);
        if (itSession == userSessions.end()) {
            helper = std::make_shared<AIHelper>();
            userSessions[session_id] = helper;
			sessionsIdsMap[user_id].push_back(session_id);
        } else {
            helper = itSession->second;
        }

        helper->restoreMessage(content, ts);
    }

    std::cout << "readDataFromMySQL finished" << std::endl;
}



void ChatServer::setThreadNum(int numThreads) {
    httpServer_.setThreadNum(numThreads);
}


void ChatServer::start() {
    httpServer_.start();
}


void ChatServer::initializeRouter() {

    httpServer_.Get("/", std::make_shared<ChatEntryHandler>(this));
    httpServer_.Get("/entry", std::make_shared<ChatEntryHandler>(this));
    
    httpServer_.Post("/login", std::make_shared<ChatLoginHandler>(this));
    
    httpServer_.Post("/register", std::make_shared<ChatRegisterHandler>(this));
    
    httpServer_.Post("/user/logout", std::make_shared<ChatLogoutHandler>(this));

    httpServer_.Get("/chat", std::make_shared<ChatHandler>(this));

    httpServer_.Post("/chat/send", std::make_shared<ChatSendHandler>(this));
 
    httpServer_.Get("/menu", std::make_shared<AIMenuHandler>(this));
    
    httpServer_.Get("/upload", std::make_shared<AIUploadHandler>(this));
   
    httpServer_.Post("/upload/send", std::make_shared<AIUploadSendHandler>(this));
    
    httpServer_.Post("/chat/history", std::make_shared<ChatHistoryHandler>(this));

    
    httpServer_.Post("/chat/send-new-session", std::make_shared<ChatCreateAndSendHandler>(this));
    httpServer_.Get("/chat/sessions", std::make_shared<ChatSessionsHandler>(this));

    httpServer_.Post("/chat/tts", std::make_shared<ChatSpeechHandler>(this));
    
    //httpServer_.Delete("/chat/session", std::make_shared<ChatDeleteSessionHandler>(this));
    httpServer_.addRoute(http::HttpRequest::kDelete, "/chat/session", std::make_shared<ChatDeleteSessionHandler>(this));
}

void ChatServer::initializeSession() {

    auto sessionStorage = std::make_unique<http::session::MemorySessionStorage>();

    auto sessionManager = std::make_unique<http::session::SessionManager>(std::move(sessionStorage));

    setSessionManager(std::move(sessionManager));
}

void ChatServer::initializeMiddleware() {

    auto corsMiddleware = std::make_shared<http::middleware::CorsMiddleware>();

    httpServer_.addMiddleware(corsMiddleware);
}


void ChatServer::packageResp(const std::string& version,
    http::HttpResponse::HttpStatusCode statusCode,
    const std::string& statusMsg,
    bool close,
    const std::string& contentType,
    int contentLen,
    const std::string& body,
    http::HttpResponse* resp)
{
    if (resp == nullptr)
    {
        LOG_ERROR << "Response pointer is null";
        return;
    }

    try
    {
        resp->setVersion(version);
        resp->setStatusCode(statusCode);
        resp->setStatusMessage(statusMsg);
        resp->setCloseConnection(close);
        resp->setContentType(contentType);
        resp->setContentLength(contentLen);
        resp->setBody(body);

        LOG_INFO << "Response packaged successfully";
    }
    catch (const std::exception& e)
    {
        LOG_ERROR << "Error in packageResp: " << e.what();

        resp->setStatusCode(http::HttpResponse::k500InternalServerError);
        resp->setStatusMessage("Internal Server Error");
        resp->setCloseConnection(true);
    }
}
