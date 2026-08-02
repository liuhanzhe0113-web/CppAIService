# MobileNetV2 ONNX assets

The image-recognition endpoint uses the following ImageNet-1K assets:

- `mobilenetv2-12.onnx`: MobileNetV2 1.0 FP32, ONNX opset 12
- `imagenet_classes.txt`: 1,000 ImageNet class names in output-index order

Model source: https://huggingface.co/onnxmodelzoo/mobilenetv2-12

Label source: https://github.com/pytorch/hub/blob/master/imagenet_classes.txt

Model SHA-256:
`c0c3f76d93fa3fd6580652a45618618a220fced18babf65774ed169de0432ad5`

The model is distributed by the ONNX Model Zoo under Apache-2.0. It expects an
RGB center crop normalized with ImageNet mean `[0.485, 0.456, 0.406]` and
standard deviation `[0.229, 0.224, 0.225]`.
