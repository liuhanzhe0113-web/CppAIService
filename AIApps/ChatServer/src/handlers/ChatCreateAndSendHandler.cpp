#include "../include/handlers/ChatCreateAndSendHandler.h"

namespace {

void SetCreateSessionError(const http::HttpRequest& request,
    http::HttpResponse* response,
    http::HttpResponse::HttpStatusCode status,
    const std::string& statusMessage,
    const std::string& message)
{
    json body;
    body["status"] = "error";
    body["message"] = message;
    const std::string serialized = body.dump(4);
    response->setStatusLine(request.getVersion(), status, statusMessage);
    response->setCloseConnection(false);
    response->setContentType("application/json");
    response->setContentLength(serialized.size());
    response->setBody(serialized);
}

}  // namespace

void ChatCreateAndSendHandler::handle(
    const http::HttpRequest& req,
    http::HttpResponse* resp)
{
    try {
        auto session = server_->getSessionManager()->getSession(req, resp);
        if (session->getValue("isLoggedIn") != "true") {
            SetCreateSessionError(
                req, resp, http::HttpResponse::k401Unauthorized,
                "Unauthorized", "Unauthorized");
            return;
        }

        const json requestBody = json::parse(req.getBody());
        const std::string question = requestBody.value("question", "");
        const std::string modelType = requestBody.value("modelType", "1");
        if (question.empty()) {
            throw std::invalid_argument("question is required");
        }

        AISessionIdGenerator generator;
        const std::string sessionId = generator.generate();

        json payload;
        payload["user_id"] =
            std::stoi(session->getValue("userId"));
        payload["username"] = session->getValue("username");
        payload["session_id"] = sessionId;
        payload["question"] = question;
        payload["model_type"] = modelType;
        payload["new_session"] = true;

        json result = MQManager::instance().requestTask(
            mq::kChatTaskQueue,
            "ai.chat",
            payload,
            std::chrono::seconds(120));
        if (!result.value("success", false)) {
            throw std::runtime_error(
                result.value("error", "AI chat task failed"));
        }
        result.erase("task_id");

        const std::string responseBody = result.dump(4);
        resp->setStatusLine(
            req.getVersion(), http::HttpResponse::k200Ok, "OK");
        resp->setCloseConnection(false);
        resp->setContentType("application/json");
        resp->setContentLength(responseBody.size());
        resp->setBody(responseBody);
    } catch (const MQTimeoutException& error) {
        SetCreateSessionError(
            req, resp, http::HttpResponse::k504GatewayTimeout,
            "Gateway Timeout", error.what());
    } catch (const MQException& error) {
        SetCreateSessionError(
            req, resp, http::HttpResponse::k503ServiceUnavailable,
            "Service Unavailable", error.what());
    } catch (const std::exception& error) {
        SetCreateSessionError(
            req, resp, http::HttpResponse::k400BadRequest,
            "Bad Request", error.what());
    }
}
