"""Fix RVM MobileNetV3's input sizes before converting the model with pnnx."""

import sys

import onnx
from onnx import TensorProto, helper

model = onnx.load(sys.argv[1])
graph = model.graph
# 720p source, a 512 × 288 encoder and four recurrent feature maps.
shapes = {
    "src": (1, 3, 720, 1280),
    "r1i": (1, 16, 144, 256),
    "r2i": (1, 20, 72, 128),
    "r3i": (1, 40, 36, 64),
    "r4i": (1, 64, 18, 32),
}
assert [item.name for item in graph.input] == [*shapes, "downsample_ratio"]
graph.initializer.append(helper.make_tensor("downsample_ratio", TensorProto.FLOAT, [1], [0.4]))
del graph.input[-1]
for item in graph.input:
    for dim, size in zip(item.type.tensor_type.shape.dim, shapes[item.name]):
        dim.dim_value = size
for item in graph.output:
    for dim in item.type.tensor_type.shape.dim:
        dim.ClearField("dim_param")

# RVM broadcasts a scalar zero on the first frame. Fondo always passes full
# tensors, including on frame one, so no batch-axis expansion is necessary.
for node in graph.node:
    if node.op_type == "Expand":
        assert node.input[0] in ("r1i", "r2i", "r3i", "r4i")
        node.op_type = "Identity"
        del node.input[1:]

# ncnn's Vulkan channel reduction can produce isolated opaque or transparent
# pixels at 720p. A 1x1 convolution computes the same per-pixel RGB mean.
graph.initializer.append(helper.make_tensor("average", TensorProto.FLOAT, [1, 3, 1, 1], [1 / 3] * 3))
for node in graph.node:
    if node.op_type == "ReduceMean":
        attrs = {item.name: helper.get_attribute_value(item) for item in node.attribute}
        assert attrs == {"axes": [1], "keepdims": 1}
        node.op_type = "Conv"
        del node.attribute[:]
        node.input.append("average")
        node.attribute.append(helper.make_attribute("kernel_shape", [1, 1]))

onnx.checker.check_model(model)
onnx.save(model, sys.argv[2])
