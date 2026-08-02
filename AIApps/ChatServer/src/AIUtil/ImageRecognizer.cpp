#include "../include/AIUtil/ImageRecognizer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>

ImageRecognizer::ImageRecognizer(const std::string& model_path,
    const std::string& label_path)
    : env(ORT_LOGGING_LEVEL_WARNING, "ImageRecognizer")
{
    Ort::SessionOptions session_options;
    session_options.SetIntraOpNumThreads(1);
    session_options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_EXTENDED);

    const std::filesystem::path model_file = std::filesystem::u8path(model_path);
    session = std::make_unique<Ort::Session>(env, model_file.c_str(), session_options);
    allocator = std::make_unique<Ort::AllocatorWithDefaultOptions>();


    input_name = session->GetInputNameAllocated(0, *allocator).get();
    output_name = session->GetOutputNameAllocated(0, *allocator).get();


    input_shape = session->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
    input_height = static_cast<int>(input_shape[2]);
    input_width = static_cast<int>(input_shape[3]);


    LoadLabels(label_path);
}

void ImageRecognizer::LoadLabels(const std::string& label_path) {
    std::ifstream infile(label_path);
    if (!infile.is_open()) {
        throw std::runtime_error("Failed to open label file: " + label_path);
    }

    std::string line;
    while (std::getline(infile, line)) {
        if (!line.empty()) {
            labels.push_back(line);
        }
    }
    infile.close();

    if (labels.empty()) {
        throw std::runtime_error("No labels loaded from file: " + label_path);
    }
}

std::string ImageRecognizer::PredictFromFile(const std::string& image_path) {
    cv::Mat img = cv::imread(image_path);
    if (img.empty()) {
        throw std::runtime_error("Failed to load image: " + image_path);
    }
    return PredictFromMat(img);
}

std::string ImageRecognizer::PredictFromBuffer(const std::vector<unsigned char>& image_data) {
    return PredictDetailedFromBuffer(image_data).label;
}

ImagePrediction ImageRecognizer::PredictDetailedFromBuffer(
    const std::vector<unsigned char>& image_data)
{
    cv::Mat img = cv::imdecode(image_data, cv::IMREAD_COLOR);
    if (img.empty()) {
        throw std::runtime_error("Failed to decode image from buffer");
    }
    return PredictDetailedFromMat(img);
}

std::string ImageRecognizer::PredictFromMat(const cv::Mat& img_raw) {
    return PredictDetailedFromMat(img_raw).label;
}

ImagePrediction ImageRecognizer::PredictDetailedFromMat(const cv::Mat& img_raw) {
    std::lock_guard<std::mutex> lock(predictionMutex_);
    if (img_raw.empty()) {
        throw std::runtime_error("Input image is empty");
    }

    // MobileNetV2 expects an RGB center crop normalized with ImageNet statistics.
    cv::Mat rgb;
    cv::cvtColor(img_raw, rgb, cv::COLOR_BGR2RGB);

    const int resize_short_side = 256;
    const double scale = static_cast<double>(resize_short_side) /
        static_cast<double>(std::min(rgb.rows, rgb.cols));
    cv::resize(rgb, rgb, cv::Size(), scale, scale, cv::INTER_LINEAR);

    if (rgb.cols < input_width || rgb.rows < input_height) {
        throw std::runtime_error("Input image is too small after resize");
    }
    const int crop_x = (rgb.cols - input_width) / 2;
    const int crop_y = (rgb.rows - input_height) / 2;
    cv::Mat img = rgb(cv::Rect(crop_x, crop_y, input_width, input_height)).clone();
    img.convertTo(img, CV_32F, 1.0 / 255.0);

    const std::array<float, 3> mean = { 0.485f, 0.456f, 0.406f };
    const std::array<float, 3> stddev = { 0.229f, 0.224f, 0.225f };
    std::vector<cv::Mat> channels;
    cv::split(img, channels);
    for (size_t i = 0; i < channels.size(); ++i) {
        channels[i] = (channels[i] - mean[i]) / stddev[i];
    }
    cv::merge(channels, img);

    // NHWC -> NCHW. The image is already RGB, so channel swapping is disabled.
    cv::Mat blob = cv::dnn::blobFromImage(img, 1.0, cv::Size(), cv::Scalar(), false, false);

    std::vector<int64_t> dims = { 1, 3, input_height, input_width };
    size_t input_tensor_size = 1 * 3 * input_height * input_width;

    Ort::MemoryInfo memory_info = Ort::MemoryInfo::CreateCpu(
        OrtAllocatorType::OrtArenaAllocator, OrtMemType::OrtMemTypeDefault);

    Ort::Value input_tensor = Ort::Value::CreateTensor<float>(
        memory_info, blob.ptr<float>(), input_tensor_size, dims.data(), dims.size());

    // Run inference
    const char* input_names[] = { input_name.c_str() };
    const char* output_names[] = { output_name.c_str() };

    auto output_tensors = session->Run(
        Ort::RunOptions{ nullptr },
        input_names, &input_tensor, 1,
        output_names, 1
    );

    float* output_data = output_tensors.front().GetTensorMutableData<float>();

    // argmax
    const auto output_info = output_tensors.front().GetTensorTypeAndShapeInfo();
    const size_t output_count = output_info.GetElementCount();
    const size_t num_classes = std::min(output_count, labels.size());
    if (num_classes == 0) {
        throw std::runtime_error("Model returned no classes");
    }
    const auto prediction = std::max_element(
        output_data, output_data + num_classes);
    const int pred_class = static_cast<int>(prediction - output_data);

    if (pred_class >= 0 && pred_class < (int)labels.size()) {
        const float maxScore = *prediction;
        double exponentialSum = 0.0;
        for (size_t index = 0; index < num_classes; ++index) {
            exponentialSum += std::exp(
                static_cast<double>(output_data[index] - maxScore));
        }
        const float confidence = exponentialSum > 0.0
            ? static_cast<float>(1.0 / exponentialSum)
            : 0.0f;
        return { labels[pred_class], confidence };
    }
    return { "Unknown", 0.0f };
}
