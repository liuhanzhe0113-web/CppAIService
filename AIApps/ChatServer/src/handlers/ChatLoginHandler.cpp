#include "../include/handlers/ChatLoginHandler.h"
#include "../../../HttpServer/include/utils/RedisUtil.h"

void ChatLoginHandler::handle(const http::HttpRequest& req, http::HttpResponse* resp)
{
    
    auto contentType = req.getHeader("Content-Type");
    if (contentType.empty() || contentType != "application/json" || req.getBody().empty())
    {
        LOG_INFO << "content" << req.getBody();
        resp->setStatusLine(req.getVersion(), http::HttpResponse::k400BadRequest, "Bad Request");
        resp->setCloseConnection(true);
        resp->setContentType("application/json");
        resp->setContentLength(0);
        resp->setBody("");
        return;
    }


    try
    {
        json parsed = json::parse(req.getBody());
        std::string username = parsed["username"];
        std::string password = parsed["password"];

        int userId = queryUserId(username, password);
        if (userId != -1)
        {

            auto session = server_->getSessionManager()->getSession(req, resp);


            session->setValue("userId", std::to_string(userId));
            session->setValue("username", username);
            session->setValue("isLoggedIn", "true");
            if (server_->onlineUsers_.find(userId) == server_->onlineUsers_.end() || server_->onlineUsers_[userId] == false)
            {
                {
                    std::lock_guard<std::mutex> lock(server_->mutexForOnlineUsers_);
                    server_->onlineUsers_[userId] = true;
                }

                // 更新 Redis 用户缓存
                try {
                    if (http::RedisUtil::getInstance().isAvailable()) {
                        json userData;
                        userData["userId"] = userId;
                        userData["username"] = username;
                        userData["online"] = true;
                        http::RedisUtil::getInstance().getCache().setUserCache(userId, userData.dump(), 600);
                        std::cout << "[LoginHandler] User cache updated in Redis" << std::endl;
                    }
                } catch (const std::exception& e) {
                    std::cerr << "[LoginHandler] Redis cache update failed: " << e.what() << std::endl;
                }

                json successResp;
                successResp["success"] = true;
                successResp["userId"] = userId;
                std::string successBody = successResp.dump(4);

                resp->setStatusLine(req.getVersion(), http::HttpResponse::k200Ok, "OK");
                resp->setCloseConnection(false);
                resp->setContentType("application/json");
                resp->setContentLength(successBody.size());
                resp->setBody(successBody);
                return;
            }
            else
            {

                json failureResp;
                failureResp["success"] = false;
                failureResp["error"] = "˺ط¼";
                std::string failureBody = failureResp.dump(4);

                resp->setStatusLine(req.getVersion(), http::HttpResponse::k403Forbidden, "Forbidden");
                resp->setCloseConnection(true);
                resp->setContentType("application/json");
                resp->setContentLength(failureBody.size());
                resp->setBody(failureBody);
                return;
            }
        }
        else 
        {
            json failureResp;
            failureResp["status"] = "error";
            failureResp["message"] = "Invalid username or password";
            std::string failureBody = failureResp.dump(4);

            resp->setStatusLine(req.getVersion(), http::HttpResponse::k401Unauthorized, "Unauthorized");
            resp->setCloseConnection(false);
            resp->setContentType("application/json");
            resp->setContentLength(failureBody.size());
            resp->setBody(failureBody);
            return;
        }
    }
    catch (const std::exception& e)
    {
        json failureResp;
        failureResp["status"] = "error";
        failureResp["message"] = e.what();
        std::string failureBody = failureResp.dump(4);

        resp->setStatusLine(req.getVersion(), http::HttpResponse::k400BadRequest, "Bad Request");
        resp->setCloseConnection(true);
        resp->setContentType("application/json");
        resp->setContentLength(failureBody.size());
        resp->setBody(failureBody);
        return;
    }

}

int ChatLoginHandler::queryUserId(const std::string& username, const std::string& password)
{
    // 尝试从 Redis 缓存获取用户认证信息
    try {
        if (http::RedisUtil::getInstance().isAvailable()) {
            std::string cacheKey = "auth:" + username + ":" + password;
            std::string cachedUserId = http::RedisUtil::getInstance().getCache().get(cacheKey);
            
            if (!cachedUserId.empty()) {
                std::cout << "[LoginHandler] User auth cache hit: " << username << std::endl;
                return std::stoi(cachedUserId);
            }
            std::cout << "[LoginHandler] User auth cache miss: " << username << std::endl;
        }
    } catch (const std::exception& e) {
        std::cerr << "[LoginHandler] Redis cache read failed: " << e.what() << std::endl;
    }

    // 缓存未命中，查询数据库
    std::string sql = "SELECT id FROM users WHERE username = ? AND password = ?";
    // std::vector<std::string> params = {username, password};
    auto res = mysqlUtil_.executeQuery(sql, username, password);
    if (res->next())
    {
        int id = res->getInt("id");
        
        // 将结果写入缓存
        try {
            if (http::RedisUtil::getInstance().isAvailable()) {
                std::string cacheKey = "auth:" + username + ":" + password;
                http::RedisUtil::getInstance().getCache().set(cacheKey, std::to_string(id), 600);
                std::cout << "[LoginHandler] User auth cached: " << username << std::endl;
            }
        } catch (const std::exception& e) {
            std::cerr << "[LoginHandler] Redis cache write failed: " << e.what() << std::endl;
        }
        
        return id;
    }

    return -1;
}

