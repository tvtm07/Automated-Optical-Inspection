import onnx

print("Đang đọc model và nuốt file .data vào trong...")
# Lệnh load này sẽ tự động tìm và nạp luôn file .data nằm cạnh nó
model = onnx.load("model2_float.onnx")

# Lưu ra một file mới, ép buộc gộp chung tất cả vào 1 khối duy nhất
onnx.save_model(model, "model2_float_single.onnx", save_as_external_data=False)

print("Đã nhồi thành công! Hãy up file model2_float_single.onnx lên web.")