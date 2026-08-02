#include "../include/handlers/ChatDeleteSessionHandler.h"

void ChatDeleteSessionHandler::handle(const http::HttpRequest& req, http::HttpResponse* resp)
{
    try
    {
        auto session = server_->getSessionManager()->getSession(req, resp);
        LOG_INFO << "session->getValue(\"isLoggedIn\") = " << session->getValue("isLoggedIn");
        if (session->getValue("isLoggedIn") != "true")
        {
            json errorResp;
            errorResp["status"] = "error";
            errorResp["message"] = "Unauthorized";
            std::string errorBody = errorResp.dump(4);

            server_->packageResp(req.getVersion(), http::HttpResponse::k401Unauthorized,
                "Unauthorized", true, "application/json", errorBody.size(),
                errorBody, resp);
            return;
        }

        int userId = std::stoi(session->getValue("userId"));

        std::string sessionId;
        auto body = req.getBody();
        if (!body.empty()) {
            auto j = json::parse(body);
            if (j.contains("sessionId")) sessionId = j["sessionId"];
        }

        if (sessionId.empty()) {
            json errorResp;
            errorResp["status"] = "error";
            errorResp["message"] = "sessionId is required";
            std::string errorBody = errorResp.dump(4);

            server_->packageResp(req.getVersion(), http::HttpResponse::k400BadRequest,
                "Bad Request", true, "application/json", errorBody.size(),
                errorBody, resp);
            return;
        }

        {
            std::lock_guard<std::mutex> lock(server_->mutexForChatInformation);
            auto& userSessions = server_->chatInformation[userId];
            userSessions.erase(sessionId);
        }

        {
            std::lock_guard<std::mutex> lock(server_->mutexForSessionsId);
            auto& sessions = server_->sessionsIdsMap[userId];
            auto it = std::find(sessions.begin(), sessions.end(), sessionId);
            if (it != sessions.end()) {
                sessions.erase(it);
            }
        }

        json databasePayload;
        databasePayload["source"] = "session_deletion";
        databasePayload["sql"] =
            "DELETE FROM chat_message WHERE id = "
            + std::to_string(userId)
            + " AND session_id = '" + sessionId + "'";
        MQManager::instance().publishTask(
            mq::kDatabaseTaskQueue,
            "database.write",
            databasePayload);

        json successResp;
        successResp["success"] = true;
        successResp["message"] = "Session deleted successfully";

        std::string successBody = successResp.dump(4);

        resp->setStatusLine(req.getVersion(), http::HttpResponse::k200Ok, "OK");
        resp->setCloseConnection(false);
        resp->setContentType("application/json");
        resp->setContentLength(successBody.size());
        resp->setBody(successBody);
        return;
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
    }
}
