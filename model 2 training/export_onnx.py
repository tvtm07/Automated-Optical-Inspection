import torch
import timm

model = timm.create_model('mobilenetv2_050', pretrained=False, num_classes=2)
model.load_state_dict(torch.load('model2_best_bal_acc.pt', map_location='cpu'))
model.eval()

dummy_input = torch.randn(1, 3, 128, 128)

# Thêm opset_version=13 để STM32 hiểu được
torch.onnx.export(model, dummy_input, "model2_float.onnx", 
                  input_names=['input'], output_names=['output'],
                  opset_version=13)
                  
print("Đã xuất chuẩn ONNX Opset 13 thành công!")