import pandas as pd
import numpy as np
import os
import torch
from torchvision import transforms
from PIL import Image

# --- CẤU HÌNH ---
CSV_FILE = 'tong_hop_nhan.csv'
IMG_DIR = '.'             # Thư mục chứa ảnh (hiện tại là thư mục hiện hành)
NUM_CALIB = 150           # Số lượng ảnh để ép kiểu (ST khuyên dùng 100-200)

print(f"Bắt đầu trích xuất {NUM_CALIB} ảnh làm Calibration Data...")

# 1. Bê nguyên bộ tiền xử lý (Transform) từ file Train sang đây
# Tuyệt đối không thay đổi các con số này để đảm bảo đồng nhất với lúc train
transform = transforms.Compose([
    transforms.Resize((128, 128)),
    transforms.ToTensor(),
    transforms.Normalize(mean=[0.485, 0.456, 0.406], std=[0.229, 0.224, 0.225])
])

# 2. Đọc file nhãn tổng hợp và bốc ngẫu nhiên 150 ảnh
df = pd.read_csv(CSV_FILE)
df_calib = df.sample(n=NUM_CALIB, random_state=42).reset_index(drop=True)

calib_data = []

# 3. Quét qua 150 ảnh, tiền xử lý và gom lại
for idx, row in df_calib.iterrows():
    img_path = os.path.join(IMG_DIR, row['path'])
    
    try:
        img = Image.open(img_path).convert("RGB")
        # Áp dụng Transform -> Trở thành Tensor kích thước [3, 128, 128]
        img_tensor = transform(img)
        # Ép về Numpy array và lưu tạm vào list
        calib_data.append(img_tensor.numpy())
    except Exception as e:
        print(f"Lỗi đọc ảnh {img_path}: {e}")

# 4. Gộp toàn bộ thành một khối ma trận 4 chiều (Batch, Channel, Height, Width)
# Kích thước khối này sẽ đúng chuẩn là: (150, 3, 128, 128)
calib_array = np.stack(calib_data, axis=0)

# 5. Lưu ra file .npy
# Lưu thành .npz và đặt tên mảng bên trong là 'input' (giống tên input của ONNX)
np.savez('calibration_data.npz', input=calib_array)

print("Kích thước khối dữ liệu (Batch, C, H, W):", calib_array.shape)
print("Hoàn tất! Hãy upload file 'calibration_data.npz' lên web STM32Cube.AI.")