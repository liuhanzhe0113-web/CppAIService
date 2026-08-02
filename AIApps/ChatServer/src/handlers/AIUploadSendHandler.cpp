#include "../include/handlers/AIUploadSendHandler.h"

namespace {

void SetImageTaskError(const http::HttpRequest& request,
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

void AIUploadSendHandler::handle(
    const http::HttpRequest& req,
    http::HttpResponse* resp)
{
    try {
        auto session = server_->getSessionManager()->getSession(req, resp);
        if (session->getValue("isLoggedIn") != "true") {
            SetImageTaskError(
                req, resp, http::HttpResponse::k401Unauthorized,
                "Unauthorized", "Unauthorized");
            return;
        }

        const json requestBody = json::parse(req.getBody());
        const std::string imageBase64 =
            requestBody.value("image", "");
        if (imageBase64.empty()) {
            throw std::invalid_argument("No image data provided");
        }

        json payload;
        payload["user_id"] =
            std::stoi(session->getValue("userId"));
        payload["filename"] = requestBody.value("filename", "");
        payload["image_base64"] = imageBase64;

        json result = MQManager::instance().requestTask(
            mq::kImageTaskQueue,
            "ai.image",
            payload,
            std::chrono::seconds(60));
        if (!result.value("success", false)) {
            throw std::runtime_error(
                result.value("error", "Image recognition task failed"));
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
        SetImageTaskError(
            req, resp, http::HttpResponse::k504GatewayTimeout,
            "Gateway Timeout", error.what());
    } catch (const MQException& error) {
        SetImageTaskError(
            req, resp, http::HttpResponse::k503ServiceUnavailable,
            "Service Unavailable", error.what());
    } catch (const std::exception& error) {
        SetImageTaskError(
            req, resp, http::HttpResponse::k400BadRequest,
            "Bad Request", error.what());
    }
}
