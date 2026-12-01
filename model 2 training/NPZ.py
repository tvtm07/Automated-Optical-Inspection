import pandas as pd
import numpy as np
import os
from torchvision import transforms
from PIL import Image

# --- CẤU HÌNH ---
CSV_FILE = 'tong_hop_nhan.csv'
IMG_DIR = '.'             
NUM_CALIB = 32           # Lấy 32 ảnh để web ST chạy nhanh, không bị treo timeout

print(f"Bắt đầu trích xuất {NUM_CALIB} ảnh làm Calibration Data...")

# Tiền xử lý giống hệt lúc train
transform = transforms.Compose([
    transforms.Resize((128, 128)),
    transforms.ToTensor(),
    transforms.Normalize(mean=[0.485, 0.456, 0.406], std=[0.229, 0.224, 0.225])
])

df = pd.read_csv(CSV_FILE)
df_calib = df.sample(n=NUM_CALIB, random_state=42).reset_index(drop=True)

calib_data = []

for idx, row in df_calib.iterrows():
    img_path = os.path.join(IMG_DIR, row['path'])
    try:
        img = Image.open(img_path).convert("RGB")
        img_tensor = transform(img)
        calib_data.append(img_tensor.numpy())
    except Exception as e:
        print(f"Lỗi đọc ảnh {img_path}: {e}")

calib_array = np.stack(calib_data, axis=0)

# Ép kiểu và lưu chuẩn file .npz, đặt tên mảng bên trong là 'input'
np.savez('calibration_data.npz', input=calib_array)

print("Kích thước khối dữ liệu (Batch, C, H, W):", calib_array.shape)
print("Hoàn tất! Hãy upload file 'calibration_data.npz' lên web STM32Cube.AI.")